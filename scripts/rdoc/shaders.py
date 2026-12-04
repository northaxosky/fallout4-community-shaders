import csv
import hashlib
import math
import os
import statistics

import renderdoc as rd

from bindings import output_targets, pipeline_state, stage_shader
from common import plain_path, resource_id
from fxc import compile_recipe, dxbc_chunks, shader_recipe, source_path

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_COUNTERS = (
    ("gpuSeconds", rd.GPUCounter.EventGPUDuration),
    ("samplesPassed", rd.GPUCounter.SamplesPassed),
    ("psInvocations", rd.GPUCounter.PSInvocations),
    ("csInvocations", rd.GPUCounter.CSInvocations),
)


def stock_keys(table_path):
    keys = {}
    with open(table_path, "r", encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("#"):
                continue
            fields = line.split("\t")
            keys.setdefault(fields[4], []).append(
                "{} {} {} {}".format(fields[0], fields[1], fields[2], fields[3]))
    return keys


def default_table():
    return os.path.join(_REPO_ROOT, "tests", "data", "stock-shader-identity-AE.tsv")


def default_shader_root():
    return os.path.join(_REPO_ROOT, "build", "ShaderStage", "Shaders")


def default_compiler():
    # The SDK compiler the AE identity gate pins; build it once to stage it.
    return os.path.join(_REPO_ROOT, "build", "windows", "x64", "releasedbg",
                        "StockShaderIdentityTests", "d3dcompiler_47.dll")


def _cost_shader(state, kind):
    if kind == "dispatch":
        return stage_shader(state, "compute")
    stage_name, shader = stage_shader(state, "pixel")
    if resource_id(shader.resourceId):
        return stage_name, shader
    # Depth-only draws cost their vertex shader.
    return stage_shader(state, "vertex")


def shader_draws(session, actions):
    shaders = {}
    for item in actions.actions:
        if item["kind"] not in ("drawcall", "dispatch"):
            continue
        state = pipeline_state(session, item["eventId"], False)
        stage_name, shader = _cost_shader(state, item["kind"])
        rid = resource_id(shader.resourceId)
        record = shaders.get(rid)
        if record is None:
            record = shaders[rid] = {
                "shaderId": rid,
                "resource": shader.resourceId,
                "stage": stage_name,
                "reflection": shader.reflection,
                "events": [],
            }
        record["events"].append(item["eventId"])
    return shaders


def shader_identity(session, record, table):
    reflection = record["reflection"]
    data = bytes(reflection.rawBytes) if reflection is not None else b""
    sha1 = hashlib.sha1(data).hexdigest() if data else ""
    files = [item.filename for item in reflection.debugInfo.files] if data else []
    recipe = shader_recipe(data, files) if data else None
    return {
        "shaderId": record["shaderId"],
        "name": session.name(record["shaderId"]),
        "stage": record["stage"],
        "sha1": sha1,
        # Stock bytecode carries no RDEF, so its raw hash is the table identity.
        "stockKeys": table.get(sha1, []),
        "recipe": recipe,
    }


def fetch_counters(session, names=None):
    wanted = [(name, counter) for name, counter in _COUNTERS
              if names is None or name in names]
    available = set(session.controller.EnumerateCounters())
    wanted = [(name, counter) for name, counter in wanted if counter in available]
    by_counter = dict((int(counter), name) for name, counter in wanted)
    values = {}
    for item in session.controller.FetchCounters([counter for _, counter in wanted]):
        name = by_counter[int(item.counter)]
        value = item.value.d if name == "gpuSeconds" else item.value.u64
        values.setdefault(item.eventId, {})[name] = value
    return values


def median_counters(session, repeat):
    # One replay swings with GPU clocks; take the per-event median.
    passes = [fetch_counters(session) for _ in range(repeat)]
    merged = {}
    for event, values in passes[0].items():
        merged[event] = dict(
            (name, statistics.median(item[event][name] for item in passes))
            for name in values)
    return merged


def shader_costs(session, actions, table_path, repeat, out_dir):
    table = stock_keys(table_path)
    shader_root = default_shader_root()
    counters = median_counters(session, repeat)
    rows = []
    for record in shader_draws(session, actions).values():
        row = shader_identity(session, record, table)
        row["draws"] = len(record["events"])
        for name, _ in _COUNTERS:
            row[name] = sum(counters.get(event, {}).get(name, 0)
                            for event in record["events"])
        row["firstEventId"] = record["events"][0]
        row["marker"] = actions.marker_name_for_event(record["events"][0])
        row["eventIds"] = record["events"]
        rows.append(row)
    rows.sort(key=lambda item: item["gpuSeconds"], reverse=True)
    frame_seconds = sum(item.get("gpuSeconds", 0) for item in counters.values())
    path = os.path.join(out_dir, "shader-costs.tsv")
    with open(path, "w", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(["stage", "name", "shaderId", "sha1", "draws", "gpuMs",
                         "samplesPassed", "psInvocations", "csInvocations",
                         "firstEventId", "marker", "stockKeys", "source", "defines"])
        for row in rows:
            recipe = row["recipe"] or {}
            writer.writerow([
                row["stage"], row["name"], row["shaderId"], row["sha1"], row["draws"],
                "{:.4f}".format(row["gpuSeconds"] * 1000.0), row["samplesPassed"],
                row["psInvocations"], row["csInvocations"], row["firstEventId"], row["marker"],
                ";".join(row["stockKeys"]), _source_column(recipe, shader_root),
                " ".join(name + ("=" + value if value else "")
                         for name, value in recipe.get("defines", []))])
    return {
        "table": plain_path(table_path),
        "frameGpuMs": frame_seconds * 1000.0,
        "repeat": repeat,
        "tsv": plain_path(path),
        "shaders": rows,
    }


def _source_column(recipe, shader_root):
    if not recipe:
        return ""
    return source_path(recipe["source"], shader_root) or recipe["source"]


def _target_subresources(session, view):
    rid = view["resourceId"]
    texture = session.texture_description(rid)
    if texture is None:
        return []
    mip = int(view["firstMip"] or 0)
    first = int(view["firstSlice"] or 0)
    slices = range(first, first + max(1, int(view["numSlices"] or 1)))
    slices = [index for index in slices if index < max(1, texture.arraysize)]
    return [(rid, mip, index, sample) for index in slices
            for sample in range(max(1, texture.msSamp))]


def output_subresources(session, events):
    found = set()
    for event in events:
        for view in output_targets(session, pipeline_state(session, event, False)):
            found.update(_target_subresources(session, view))
    return sorted(found)


def hash_outputs(session, event, subresources):
    session.controller.SetFrameEvent(event, True)
    hashes = {}
    for rid, mip, index, sample in subresources:
        texture = session.texture_description(rid)
        data = session.controller.GetTextureData(
            texture.resourceId, rd.Subresource(mip, index, sample))
        key = "{}#{}/{}/{}".format(session.name(rid), mip, index, sample)
        hashes[key] = hashlib.sha1(bytes(data)).hexdigest()
    return hashes


def _stats(values):
    return {
        "mean": statistics.mean(values),
        "stdev": statistics.stdev(values) if len(values) > 1 else 0.0,
        "min": min(values),
        "median": statistics.median(values),
        "max": max(values),
        "samples": values,
    }


def candidate_bytecode(original, candidate, compiler):
    data = bytes(original.rawBytes)
    if candidate == "capture":
        return data, None
    if os.path.isdir(candidate):
        recipe = shader_recipe(data, [item.filename for item in original.debugInfo.files])
        if recipe is None:
            raise ValueError("Shader has no SPDB recipe to recompile; pass a .dxbc file")
        return compile_recipe(recipe, candidate, compiler), recipe
    with open(candidate, "rb") as stream:
        return stream.read(), None


def shader_swap(session, actions, event_id, candidate, repeat, compiler, out_dir):
    controller = session.controller
    record = next((item for item in shader_draws(session, actions).values()
                   if event_id in item["events"]), None)
    if record is None:
        raise ValueError("Event {} is not a draw or dispatch".format(event_id))
    original = record["reflection"]
    events = record["events"]
    bytecode, recipe = candidate_bytecode(original, candidate, compiler)
    original_chunks = dxbc_chunks(bytes(original.rawBytes))
    candidate_chunks = dxbc_chunks(bytecode)
    with open(os.path.join(out_dir, "candidate.dxbc"), "wb") as stream:
        stream.write(bytecode)

    region = actions.marker_for_event(events[-1])
    checkpoints = {
        "passEnd": region["endEventId"] if region else events[-1],
        "frameEnd": actions.actions[-1]["eventId"],
    }
    subresources = output_subresources(session, events + [checkpoints["frameEnd"]])
    shader = record["resource"]
    replacement, errors = controller.BuildTargetShader(
        original.entryPoint, rd.ShaderEncoding.DXBC, bytecode,
        rd.ShaderCompileFlags(), original.stage)
    if resource_id(replacement) == 0:
        raise RuntimeError("BuildTargetShader failed: " + str(errors))

    def run_variant(replaced):
        if replaced:
            controller.ReplaceResource(shader, replacement)
        else:
            controller.RemoveReplacement(shader)
        timing = fetch_counters(session, ("gpuSeconds",))
        return (sum(timing.get(event, {}).get("gpuSeconds", 0) for event in events),
                sum(item.get("gpuSeconds", 0) for item in timing.values()))

    try:
        outputs = {}
        for replaced in (False, True):
            if replaced:
                controller.ReplaceResource(shader, replacement)
            outputs[replaced] = dict(
                (name, hash_outputs(session, event, subresources))
                for name, event in checkpoints.items())
        samples = {False: [], True: []}
        # Interleaved so clock and thermal drift hit both variants alike.
        for _ in range(repeat):
            for replaced in (False, True):
                samples[replaced].append(run_variant(replaced))
    finally:
        controller.RemoveReplacement(shader)
        controller.FreeTargetResource(replacement)

    comparison = {}
    for name in checkpoints:
        before, after = outputs[False][name], outputs[True][name]
        comparison[name] = {
            "identical": before == after,
            "differing": sorted(key for key in before if before[key] != after.get(key)),
            "targets": before,
        }
    timing = {}
    for label, index in (("shaderDraws", 0), ("frame", 1)):
        base = _stats([item[index] * 1000.0 for item in samples[False]])
        swap = _stats([item[index] * 1000.0 for item in samples[True]])
        # Paired per iteration: replay clocks drift more than they jitter.
        paired = _stats([after - before for before, after
                         in zip(base["samples"], swap["samples"])])
        timing[label] = {
            "baselineMs": base,
            "candidateMs": swap,
            "deltaPercent": 100.0 * paired["mean"] / base["mean"],
            # Two standard errors of the paired mean difference.
            "resolvablePercent": 200.0 * paired["stdev"] / math.sqrt(repeat) / base["mean"],
        }
    return {
        "eventId": event_id,
        "shaderId": record["shaderId"],
        "shaderName": session.name(record["shaderId"]),
        "stage": record["stage"],
        "affectedEvents": events,
        "candidate": candidate if candidate == "capture" else plain_path(candidate),
        "recipe": recipe,
        "candidateBytes": len(bytecode),
        "shexIdentical": "SHEX" in original_chunks and
                         original_chunks.get("SHEX") == candidate_chunks.get("SHEX"),
        # RenderDoc binds any bytecode; a changed signature misreads the pipeline.
        "signaturesIdentical": all(original_chunks.get(name) == candidate_chunks.get(name)
                                   for name in ("ISGN", "OSGN")),
        "checkpoints": checkpoints,
        "outputs": comparison,
        "repeat": repeat,
        "timing": timing,
    }
