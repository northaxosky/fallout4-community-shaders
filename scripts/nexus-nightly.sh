#!/usr/bin/env bash
set -euo pipefail

fail() {
    echo "::error::$*"
    exit 1
}

skip() {
    echo "::notice::$*"
    echo "upload=false" >> "$GITHUB_OUTPUT"
    exit 0
}

for name in GH_REPO GITHUB_OUTPUT NEXUSMODS_API_KEY NEXUSMODS_MOD_ID NEXUSMODS_FILE_ID \
    NEXUSMODS_FILE_NAME NEXUSMODS_DESCRIPTION; do
    [[ -n "${!name:-}" ]] || fail "$name is not set"
done
[[ "$NEXUSMODS_API_KEY" =~ ^[[:graph:]]+$ ]] || fail "NEXUSMODS_API_KEY is malformed"
for name in NEXUSMODS_MOD_ID NEXUSMODS_FILE_ID; do
    [[ "${!name}" =~ ^[0-9]+$ ]] || fail "$name must be a number"
done
# The API caps this at 255 characters; refuse rather than cut a link.
[[ ${#NEXUSMODS_DESCRIPTION} -le 255 ]] || fail "NEXUSMODS_DESCRIPTION exceeds 255 characters"

# Sorts X.Y.Z-dev.N below X.Y.Z, so a stable release outranks its dev builds.
version_key='def key:
    (capture("^v?(?<a>[0-9]+)\\.(?<b>[0-9]+)\\.(?<c>[0-9]+)(-dev\\.(?<d>[0-9]+))?$")
        // error("not a release version: \(.)"))
    | [(.a, .b, .c | tonumber), (if .d then (.d | tonumber) else infinite end)];'

releases=$(gh api --paginate --slurp "repos/$GH_REPO/releases" | jq 'add')

devs=$(jq -c '[.[] | select(.prerelease and (.draft | not) and
    (.tag_name | test("^v[0-9]+\\.[0-9]+\\.[0-9]+-dev\\.[0-9]+$")))]' <<< "$releases")
case "$(jq length <<< "$devs")" in
    0) skip "There is no dev prerelease to upload." ;;
    1) ;;
    *) fail "Several dev prereleases exist: $(jq -r 'map(.tag_name) | join(", ")' <<< "$devs")" ;;
esac

release=$(jq -c '.[0]' <<< "$devs")
tag=$(jq -r '.tag_name' <<< "$release")
version=${tag#v}
asset="FO4CommunityShaders-$tag.zip"
jq -e --arg asset "$asset" '
    (.assets | length == 1) and .assets[0].name == $asset and
    .assets[0].state == "uploaded" and
    (.assets[0].digest // "" | test("^sha256:[0-9a-f]{64}$"))' <<< "$release" > /dev/null ||
    fail "Release $tag must hold exactly one uploaded asset named $asset with a digest"
digest=$(jq -r '.assets[0].digest | ltrimstr("sha256:")' <<< "$release")

# A stable release of this version supersedes its dev build.
newer=$(jq --arg tag "$tag" "$version_key"'
    ([.[] | select((.prerelease | not) and (.draft | not) and
        (.tag_name | test("^v[0-9]+\\.[0-9]+\\.[0-9]+$"))) | .tag_name | key[:3]] | max) as $stable
    | ($tag | key[:3]) > $stable' <<< "$releases")
[[ "$newer" == true ]] || skip "$tag is not newer than the latest stable release."

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
(umask 077 && printf 'apikey: %s\n' "$NEXUSMODS_API_KEY" > "$work/headers")
nexus() {
    curl --silent --show-error --fail --retry 3 --max-time 60 \
        --header "@$work/headers" "https://api.nexusmods.com/v3/$1"
}

files=$(nexus "mods/$NEXUSMODS_MOD_ID/files") ||
    fail "Could not list the files of Nexus mod $NEXUSMODS_MOD_ID"
jq -e --arg id "$NEXUSMODS_FILE_ID" '
    [.data.mod_files[] | select((.id | tostring) == $id)] | length == 1' \
    <<< "$files" > /dev/null ||
    fail "File $NEXUSMODS_FILE_ID is not a file of Nexus mod $NEXUSMODS_MOD_ID"

versions=$(nexus "mod-files/$NEXUSMODS_FILE_ID/versions") ||
    fail "Could not list the versions of Nexus file $NEXUSMODS_FILE_ID"
# The one live version is the nightly: named, optional and not primary.
jq -e --arg file "$NEXUSMODS_FILE_ID" --arg name "$NEXUSMODS_FILE_NAME" '
    .data.versions as $all |
    [$all[] | select(.category | IN("archived", "removed", "old_version") | not)] as $live |
    ($all | length > 0) and all($all[]; (.file.id | tostring) == $file) and
    ($live | length == 1) and $live[0].name == $name and
    $live[0].category == "optional" and ($live[0].is_primary | not)' \
    <<< "$versions" > /dev/null ||
    fail "Nexus file $NEXUSMODS_FILE_ID needs exactly one live optional, non-primary version" \
        "named $NEXUSMODS_FILE_NAME"

verdict=$(jq -r --arg tag "$tag" "$version_key"'
    ([.data.versions[].version | key] | max) as $newest
    | ($tag | key) as $candidate
    | if $candidate > $newest then "upload"
      elif $candidate == $newest then "duplicate"
      else "stale" end' <<< "$versions") ||
    fail "Nexus holds a version that is not a release version"
case "$verdict" in
    upload) ;;
    duplicate) skip "Nexus already has $version." ;;
    stale) skip "$version is older than the newest nightly on Nexus." ;;
esac

gh release download "$tag" --repo "$GH_REPO" --pattern "$asset" --dir dist
[[ "$(sha256sum "dist/$asset" | cut -d ' ' -f 1)" == "$digest" ]] ||
    fail "Downloaded $asset does not match the release digest"

{
    echo "upload=true"
    echo "version=$version"
    echo "file=dist/$asset"
} >> "$GITHUB_OUTPUT"
echo "Uploading $version to Nexus file $NEXUSMODS_FILE_ID."
