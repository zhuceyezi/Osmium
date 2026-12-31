using System.Net.Http.Json;
using System.Text.Json.Serialization;
using System.Text.Json;
using Osmium.Core.Models;
using Osmium.Update;

namespace Osmium.App.Services;

internal sealed record InstallerSignature(string KeyId, string PublicKey, string Payload, string Signature);

internal sealed record UpdateRelease(string Version, string? Notes, Dictionary<string, string>? Downloads,
    bool ChunkUpdates = false, InstallerSignature? InstallerOffer = null)
{
    internal InnoPackage? AleafyInstaller { get; init; }

    public Uri? GetDownloadUri(string kind)
    {
        return Downloads != null &&
               Downloads.TryGetValue(kind, out var link) &&
               Uri.TryCreate(link, UriKind.Absolute, out var uri) &&
               uri.Scheme == Uri.UriSchemeHttps &&
               uri.Host.Length > 0 && uri.UserInfo.Length == 0
            ? uri
            : null;
    }
}

internal static class UpdateService
{
    internal const string AleafyReleasePage = "https://github.com/zhuceyezi/Osmium/releases/latest";
    private const string AleafyRepository = "https://github.com/zhuceyezi/Osmium";
    private static readonly Uri AleafyReleaseEndpoint = new("https://api.github.com/repos/zhuceyezi/Osmium/releases/latest");
    private const string AleafyTagPrefix = "aleafy-v";

    private sealed record UpdateResponse(bool Ok, UpdateRelease? Data);
    private sealed record GitHubRelease(
        [property: JsonPropertyName("tag_name")] string? Tag,
        [property: JsonPropertyName("target_commitish")] string? Target,
        bool? Draft, bool? Prerelease, string? Body, GitHubAsset[]? Assets);
    private sealed record GitHubAsset(string? Name, string? State, string? Digest, long Size,
        [property: JsonPropertyName("browser_download_url")] string? DownloadUrl);

    private static readonly HttpClient Client = new(new HttpClientHandler
    {
        AllowAutoRedirect = false,
        Proxy = Osmium.Core.Network.LocalProxyPolicy.Instance
    })
    {
        Timeout = TimeSpan.FromSeconds(8),
        MaxResponseContentBufferSize = 128 * 1024
    };

    internal static async Task<UpdateRelease?> CheckAleafyAsync(string currentVersion, CancellationToken token)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, AleafyReleaseEndpoint);
        request.Headers.UserAgent.ParseAdd("Osmium-Aleafy");
        request.Headers.Accept.ParseAdd("application/vnd.github+json");
        using var response = await Client.SendAsync(request, token).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        var release = await response.Content.ReadFromJsonAsync<GitHubRelease>(cancellationToken: token).ConfigureAwait(false);
        if (release is not { Target: "game", Draft: false, Prerelease: false, Tag: { } tag, Assets: { } assets } ||
            !tag.StartsWith(AleafyTagPrefix, StringComparison.Ordinal))
            return null;

        int separator = tag.LastIndexOf("-r", StringComparison.Ordinal);
        if (separator <= AleafyTagPrefix.Length ||
            !Version.TryParse(tag[AleafyTagPrefix.Length..separator], out var version) ||
            version.Build < 0 || version.Revision != -1 ||
            !int.TryParse(tag.AsSpan(separator + 2), System.Globalization.NumberStyles.None,
                System.Globalization.CultureInfo.InvariantCulture, out int revision) || revision <= 0)
            return null;

        var available = new Version(version.Major, version.Minor, version.Build, revision);
        var installed = AppVersionInfo.ParseFourPart(currentVersion);
        if (installed == null || available <= installed) return null;

        string architecture = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture ==
            System.Runtime.InteropServices.Architecture.Arm64 ? "arm64" : "x64";
        string assetName = $"Osmium-Aleafy-Windows-{architecture}-v{version}-{revision}-Setup.exe";
        string download = $"{AleafyRepository}/releases/download/{tag}/{assetName}";
        var asset = assets.FirstOrDefault(item => item is { State: "uploaded" } &&
            item.Name == assetName && item.DownloadUrl == download);
        if (asset == null) throw new JsonException("Missing Aleafy Windows installer.");

        var releaseInfo = new UpdateRelease(available.ToString(), release.Body, new() { ["installer"] = download });
        if (asset.Digest is not { } digest || !digest.StartsWith("sha256:", StringComparison.Ordinal) ||
            !ReleaseIndex.IsHash(digest[7..]) || asset.Size is <= 0 or > StartupWindowsUpdate.InstallerLimit)
            throw new JsonException("Missing verified Aleafy installer.");

        string suffix = $".from-r{installed.Revision}.osd";
        var delta = assets.FirstOrDefault(item => item is { State: "uploaded" } &&
            item.Name == assetName + suffix && item.DownloadUrl == download + suffix &&
            item.Size > 0 && item.Size < asset.Size && item.Digest is { } hash &&
            hash.StartsWith("sha256:", StringComparison.Ordinal) && ReleaseIndex.IsHash(hash[7..]));
        long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        return releaseInfo with
        {
            AleafyInstaller = new InnoPackage(1, "Osmium Aleafy", "inno", architecture, releaseInfo.Version,
                download, digest[7..], asset.Size, now, now + 3600)
            {
                Delta = delta == null ? null : new InstallerDelta(download + suffix, delta.Digest![7..], delta.Size)
            }
        };
    }

    public static async Task<UpdateRelease?> CheckAsync(Uri endpoint, string currentVersion, CancellationToken token)
    {
        var release = await ReadAsync(endpoint, currentVersion, token).ConfigureAwait(false);
        return release != null && AppVersionInfo.ParseFourPart(release.Version) > AppVersionInfo.ParseFourPart(currentVersion)
            ? release : null;
    }

    internal static async Task<UpdateRelease?> ReadAsync(Uri endpoint, string currentVersion, CancellationToken token)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, endpoint);
        if (!string.IsNullOrWhiteSpace(currentVersion))
        {
            request.Headers.TryAddWithoutValidation("X-Client-Version", currentVersion.Trim());
        }

        using var response = await Client.SendAsync(request, token).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        var manifest = await response.Content.ReadFromJsonAsync<UpdateResponse>(cancellationToken: token)
            .ConfigureAwait(false);
        if (manifest is not { Ok: true })
        {
            throw new JsonException("The update service did not return a successful result.");
        }

        if (manifest.Data is not { } release) return null;
        var latest = AppVersionInfo.ParseFourPart(release.Version);
        var current = AppVersionInfo.ParseFourPart(currentVersion);
        if (latest == null || current == null)
        {
            throw new JsonException("The update version could not be read.");
        }

        return release;
    }
}
