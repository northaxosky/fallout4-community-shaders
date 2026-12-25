// dotnet run --project <this dir> -p:MaterialEditorRoot=<path> -- <out dir>
// Needs Material Editor branch feat/truepbr-v100 at d135561 or later.
using System.Text;
using MaterialLib;

var root = Path.GetFullPath(args.Length == 1 ? args[0] : throw new ArgumentException("usage: <output directory>"));
var rows = new List<string>();
var failures = 0;

const string Rock = @"pbr\rock\rock_";

Valid("minimal", s => Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds"));

Valid("nondefault", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    var c = s.Common;
    c.TileV = false;
    c.UvOffset = [0.25f, -0.5f];
    c.UvScale = [2f, 4f];
    c.Alpha = 0.75f;
    c.AlphaBlendMode = BaseMaterialFile.AlphaBlendModeType.Standard;
    c.AlphaTest = true;
    c.AlphaTestRef = 64;
    c.Refraction = true;
    c.RefractionFalloff = true;
    c.RefractionPower = 0.3f;
    c.ModelSpaceNormals = true;
    c.Emissive = true;
    c.EmissiveColor = [2.5f, 0.5f, 0.125f];
    c.EmissiveScale = 3f;
    c.ExternalEmittance = true;
    float[] values =
    [
        1.5f, 0.08f, 2.5f, 0.9f, 0.8f, 0.7f, 0.6f, 0.6f, 0.5f, 0.4f, 0.9f, 0.8f, 0.06f,
        0.3f, 0.2f, 0.1f, 0.7f, 0.25f, 2.5f, 20f, 0.1f, 3f, 0.4f, 0.3f, 0.2f, 2f,
    ];
    values.CopyTo(s.Parameters, 0);
    s.FuzzRoughnessTexture = true;
}, vanilla: b => b.EmitEnabled = false); // The vanilla keys turn emission off; the TruePBR object keeps it.

Valid("coat_all_slots", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", Rock + "glow.dds", Rock + "height.dds", Rock + "rmaos.dds", Rock + "coat.dds", Rock + "coatn.dds");
    s.FeatureFlags = Flag("twoLayer") | Flag("coloredCoat") | Flag("interlayerParallax") | Flag("coatNormal");
    Param(s, "coatStrength", 0.8f);
    Param(s, "coatRoughness", 0.2f);
});

Valid("subsurface_glint", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    s.FeatureFlags = Flag("subsurface") | Flag("glint");
    Param(s, "subsurfaceOpacity", 0.5f);
    Param(s, "microfacetRoughness", 0.2f);
});

Valid("hair", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    s.FeatureFlags = Flag("hairMarschner");
});

Valid("fuzz_roughness", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    s.FeatureFlags = Flag("fuzz");
    Param(s, "fuzzWeight", 0.6f);
    Param(s, "fuzzRoughness", 0.35f);
    s.FuzzRoughnessTexture = true;
});

Valid("foliage_thin_surface", s =>
{
    Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    s.FeatureFlags = Flag("foliage") | Flag("thinSurface");
    Param(s, "subsurfaceBalance", 0.6f);
    Param(s, "thinSurfaceSpecularWeight", 0.4f);
    Param(s, "thinSurfaceBackSpecularWeight", 0.3f);
    Param(s, "thinSurfaceBackRoughnessScale", 2f);
});

// Unknown keys at every level warn and are skipped; upstream's glint switch lives in features.
Valid("unknown_keys", s => Textures(s, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds"),
    text: t => t
        .Replace("\"version\": 2,", "\"version\": 2,\n    \"extra\": [1, 2],")
        .Replace("\"tileU\": true,", "\"tileU\": true,\n      \"tileW\": true,")
        .Replace("\"screenSpaceScale\"", "\"enabled\": true,\n        \"screenSpaceScale\"")
        .Replace("\"fuzzWeight\": 0,", "\"fuzzWeight\": 0,\n      \"innerLayerDisplacementOffset\": 0,"));

// Vanilla base color and normal are fine; a PBR-only map outside pbr\ warns.
Valid("outside_pbr", s => Textures(s, @"architecture\rock_d.dds", @"architecture\rock_n.dds", rmaos: @"architecture\rock_s.dds"));

// Only the PBR-only map is given; everything else comes from the vanilla keys. The key's case is free.
Valid("vanilla_seeded", s => Textures(s, "", "", rmaos: Rock + "rmaos.dds"), text:t => VanillaOnly(t) + ",\n  \"truePbr\": { \"textures\": { \"rmaos\": \"pbr\\\\rock\\\\rock_rmaos.dds\" } }\n}\n");

// Both separators and doubled ones name the same file.
Valid("path_separators", s => Textures(s, "pbr/rock//rock_color.dds", @"pbr\\rock\rock_n.dds", rmaos: @"pbr/rock\rock_rmaos.dds"));

// Each invalid file breaks exactly one rule; the reference validator names it.
Invalid("version_3", s => s.Version = 3);
Invalid("hair_with_glint", s => s.FeatureFlags = Flag("hairMarschner") | Flag("glint"));
Invalid("colored_coat_without_two_layer", s => s.FeatureFlags = Flag("coloredCoat"));
Invalid("two_layer_with_subsurface", s => s.FeatureFlags = Flag("twoLayer") | Flag("subsurface"));
Invalid("fuzz_with_glint", s => s.FeatureFlags = Flag("fuzz") | Flag("glint"));
Invalid("foliage_without_thin_surface", s => s.FeatureFlags = Flag("foliage"));
Invalid("parameter_above_range", s => Param(s, "coatStrength", 1.5f));
Invalid("parameter_below_range", s => Param(s, "screenSpaceScale", 0.5f));
Invalid("parameter_beyond_float", s => Param(s, "specularLevel", 0.5f), text: t => t.Replace("\"specularLevel\": 0.5", "\"specularLevel\": 1e39"));
Invalid("parameter_negative_color", s => s.Parameters[Index("fuzzColor") + 1] = -0.1f);
Invalid("emissive_scale_negative", s => s.Common.EmissiveScale = -1f);
Invalid("missing_base_color", s => s.Textures[0] = "");
Invalid("missing_rmaos", s => s.Textures[4] = "");
Invalid("interlayer_without_displacement", s => s.FeatureFlags = Flag("twoLayer") | Flag("interlayerParallax"));
Invalid("coat_normal_without_features1", s => s.FeatureFlags = Flag("twoLayer") | Flag("coatNormal"));

// The reference validator misses this; the expected text is ours.
Invalid("emittance_color_negative", s => s.Common.EmissiveColor = [1f, -0.5f, 1f], error: "Emissive Color must be finite and at least 0.");

// Malformed objects; the reference reader names the key.
Invalid("wrong_type", s => { }, text: t => t.Replace("\"alpha\": 1,", "\"alpha\": \"1\","));
Invalid("wrong_array_length", s => { }, text: t => t.Replace("\"uvScale\": [\n        1,\n        1\n      ]", "\"uvScale\": [1]"));
Invalid("syntax_error", s => { }, text: t => t.Replace("\"alphaTest\": false,", "\"alphaTest\": false"));

// Plain vanilla JSON carries no PBR material and is not a rejection.
None("no_truepbr");

File.WriteAllText(Path.Combine(root, "expected.tsv"), string.Concat(rows.OrderBy(r => r, StringComparer.Ordinal).Select(r => r + "\n")));
Console.WriteLine($"wrote {rows.Count} fixtures, {failures} generator failures");
return failures == 0 ? 0 : 1;

static uint Flag(string name) => TruePbrSchema.Features.First(f => f.Name == name).Mask;

static int Index(string name) => TruePbrSchema.Parameters.First(p => p.Name == name).Index;

static void Param(TruePbrSection s, string name, float value) => s.Parameters[Index(name)] = value;

static void Textures(TruePbrSection s, string baseColor, string normal, string emissive = "", string displacement = "",
    string rmaos = "", string features0 = "", string features1 = "")
{
    string[] paths = [baseColor, normal, emissive, displacement, rmaos, features0, features1];
    paths.CopyTo(s.Textures, 0);
}

static string Hex(float value) => BitConverter.SingleToUInt32Bits(value).ToString("x8");

static string Floats(IEnumerable<float> values) => string.Join(",", values.Select(Hex));

static string Bool(bool value) => value ? "1" : "0";

// The loader's path rule: either separator, runs collapsed to one backslash.
static string Canonical(string path)
{
    var result = new StringBuilder();
    foreach (var c in path)
    {
        bool separator = c is '/' or '\\';
        if (!separator || result.Length == 0 || result[^1] != '\\')
            result.Append(separator ? '\\' : c);
    }
    return result.ToString();
}

// "None" keeps the vanilla factors, which these fixtures leave at the engine's 6/7.
static (byte, uint, uint) Triple(BaseMaterialFile.AlphaBlendModeType mode) => mode switch
{
    BaseMaterialFile.AlphaBlendModeType.Standard => (1, 6u, 7u),
    BaseMaterialFile.AlphaBlendModeType.Additive => (1, 6u, 0u),
    BaseMaterialFile.AlphaBlendModeType.Multiplicative => (1, 4u, 1u),
    _ => (0, 6u, 7u),
};

static string VanillaOnly(string text)
{
    var at = text.IndexOf(",\n  \"TruePBR\"", StringComparison.Ordinal);
    return at < 0 ? text.TrimEnd().TrimEnd('}').TrimEnd() : text[..at];
}

// The vanilla keys of every fixture; TruePbrTests.cpp seeds from the same values.
static BGSM Vanilla(Action<BGSM>? edit)
{
    var bgsm = new BGSM
    {
        DiffuseTexture = @"textures\architecture\rock_d.dds",
        NormalTexture = @"textures\architecture\rock_n.dds",
        SmoothSpecTexture = @"textures\architecture\rock_s.dds",
        EmitEnabled = true,
    };
    edit?.Invoke(bgsm);
    return bgsm;
}

static string Json(BGSM bgsm)
{
    using var stream = new MemoryStream();
    MaterialJson.Write(stream, bgsm);
    return Encoding.UTF8.GetString(stream.ToArray()).Replace("\r\n", "\n");
}

string Emit(string name, string text)
{
    var path = Path.Combine(root, name.Replace('\\', Path.DirectorySeparatorChar) + ".bgsm");
    Directory.CreateDirectory(Path.GetDirectoryName(path)!);
    File.WriteAllBytes(path, Encoding.UTF8.GetBytes(text));
    return name.Replace('\\', '/') + ".bgsm";
}

string Build(Action<TruePbrSection> edit, Action<BGSM>? vanilla, Func<string, string>? text, bool valid)
{
    var bgsm = Vanilla(vanilla);
    var section = TruePbrSection.FromMaterial(bgsm);
    if (!valid)
        Textures(section, Rock + "color.dds", Rock + "n.dds", rmaos: Rock + "rmaos.dds");
    edit(section);
    bgsm.TruePBR = section;
    var json = Json(bgsm);
    return text?.Invoke(json) ?? json;
}

(BGSM?, List<string>, string?) Read(string text)
{
    var unknown = new List<string>();
    try
    {
        var bgsm = (BGSM)MaterialJson.Read(new MemoryStream(Encoding.UTF8.GetBytes(text)), typeof(BGSM), unknown);
        return (bgsm, unknown, null);
    }
    catch (FormatException e)
    {
        return (null, unknown, e.Message);
    }
}

void Valid(string name, Action<TruePbrSection> edit, Action<BGSM>? vanilla = null, Func<string, string>? text = null)
{
    var json = Build(edit, vanilla, text, valid: true);
    var (bgsm, unknown, error) = Read(json);
    if (bgsm?.TruePBR is not { } section) { Console.WriteLine($"{name}: reference reader rejects: {error}"); failures++; return; }
    var result = TruePbrValidator.Validate(section);
    if (result.Errors.Count > 0) { Console.WriteLine($"{name}: reference rejects: {result.Errors[0]}"); failures++; return; }
    var file = Emit(name, json);
    rows.Add($"{file}\tok\t{result.Warnings.Count}\t-\t{string.Join("\t", Describe(section, unknown))}");
}

void Invalid(string name, Action<TruePbrSection> edit, Func<string, string>? text = null, string? error = null)
{
    var json = Build(edit, null, text, valid: false);
    var (bgsm, _, readError) = Read(json);
    if (readError != null)
    {
        // Columns differ between parsers; the line is the contract.
        var cut = readError.StartsWith("JSON syntax error", StringComparison.Ordinal) ? readError.IndexOf(',') + 1 : readError.Length;
        error = readError[..cut];
    }
    else if (error == null)
    {
        var result = TruePbrValidator.Validate(bgsm!.TruePBR!);
        if (result.Errors.Count != 1) { Console.WriteLine($"{name}: expected one reference error, got {result.Errors.Count}"); failures++; return; }
        var text0 = result.Errors[0];
        var at = text0.IndexOf(" (is ", StringComparison.Ordinal);
        error = at >= 0 ? text0[..at] : text0;
    }
    var file = Emit(@"invalid\" + name, json);
    rows.Add($"{file}\treject\t0\t{error}");
}

void None(string name)
{
    var file = Emit(name, Json(Vanilla(null)));
    rows.Add($"{file}\tnone\t0\t-");
}

static List<string> Describe(TruePbrSection s, List<string> unknown)
{
    var c = s.Common;
    var (a, b, d) = Triple(c.AlphaBlendMode);
    var cells = new List<string>
    {
        $"tileFlags={(c.TileU ? 2 : 0) | (c.TileV ? 1 : 0)}",
        $"uvOffset={Floats(c.UvOffset)}",
        $"uvScale={Floats(c.UvScale)}",
        $"alpha={Hex(c.Alpha)}",
        $"blend={a}/{b}/{d}",
        $"alphaTestRef={c.AlphaTestRef}",
        $"alphaTest={Bool(c.AlphaTest)}",
        $"refraction={Bool(c.Refraction)}",
        $"refractionFalloff={Bool(c.RefractionFalloff)}",
        $"refractionPower={Hex(c.RefractionPower)}",
        $"modelSpaceNormals={Bool(c.ModelSpaceNormals)}",
        $"emitEnabled={Bool(c.Emissive)}",
        $"emittanceColor={Floats(c.EmissiveColor)}",
        $"emittanceMult={Hex(c.EmissiveScale)}",
        $"externalEmittance={Bool(c.ExternalEmittance)}",
    };
    for (var i = 0; i < TruePbrSchema.Textures.Count; i++)
        cells.Add($"{TruePbrSchema.Textures[i].Name}={Canonical(s.Textures[i])}");
    cells.Add($"version={s.Version}");
    cells.Add($"featureFlags={s.FeatureFlags}");
    cells.Add($"parameters={Floats(s.Parameters)}");
    cells.Add($"fuzzRoughnessTexture={Bool(s.FuzzRoughnessTexture)}");
    cells.Add("unknownKeys=" + (unknown.Count == 0 ? "-" : string.Join(",", unknown)));
    return cells;
}
