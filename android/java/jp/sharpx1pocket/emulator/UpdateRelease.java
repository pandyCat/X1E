package jp.sharpx1pocket.emulator;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.os.Build;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Locale;

final class UpdateRelease {
    private static final String REPOSITORY = "pandyCat/X1E";
    private static final String LATEST = "https://api.github.com/repos/" + REPOSITORY + "/releases/latest";
    private static final int MAX_APK_SIZE = 64 * 1024 * 1024;

    final String tag;
    private final URL apkUrl;
    private final long size, versionCode;
    private final String sha256;

    private UpdateRelease(String tag, URL apkUrl, long size, long versionCode, String sha256) {
        this.tag = tag;
        this.apkUrl = apkUrl;
        this.size = size;
        this.versionCode = versionCode;
        this.sha256 = sha256;
    }

    static UpdateRelease check(Context context) throws IOException, JSONException, PackageManager.NameNotFoundException {
        JSONObject release = readJson(new URL(LATEST), 1024 * 1024, true);
        if (release == null) return null;
        JSONArray assets = release.getJSONArray("assets");
        for (String abi : Build.SUPPORTED_ABIS) {
            String name = "SharpX1Pocket-" + abi;
            JSONObject apk = asset(assets, name + ".apk");
            JSONObject metadata = asset(assets, name + ".update.json");
            if (apk == null || metadata == null) continue;
            JSONObject update = readJson(downloadUrl(metadata), 8192, false);
            long versionCode = update.getLong("versionCode");
            if (versionCode <= versionCode(context.getPackageManager().getPackageInfo(context.getPackageName(), 0))) {
                return null;
            }
            long size = apk.getLong("size");
            String sha256 = update.getString("sha256");
            if (size <= 0 || size > MAX_APK_SIZE || !sha256.matches("[0-9a-fA-F]{64}")) {
                throw new IOException("Invalid release asset metadata");
            }
            return new UpdateRelease(release.getString("tag_name"), downloadUrl(apk), size, versionCode, sha256);
        }
        return null;
    }

    void download(Context context, File destination) throws IOException, PackageManager.NameNotFoundException {
        MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new IOException(error);
        }
        HttpURLConnection connection = open(apkUrl);
        long total = 0;
        try {
            if (connection.getResponseCode() != HttpURLConnection.HTTP_OK) throw new IOException("APK download failed");
            try (InputStream input = connection.getInputStream();
                 FileOutputStream output = new FileOutputStream(destination)) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = read(input, buffer)) != -1) {
                    total += count;
                    if (total > size) throw new IOException("APK exceeds its release size");
                    digest.update(buffer, 0, count);
                    output.write(buffer, 0, count);
                }
            }
        } finally {
            connection.disconnect();
        }
        StringBuilder actual = new StringBuilder(64);
        for (byte value : digest.digest()) actual.append(String.format(Locale.ROOT, "%02x", value & 0xff));
        if (total != size || !sha256.equalsIgnoreCase(actual.toString())) {
            throw new IOException("APK checksum mismatch");
        }
        verifyPackage(context, destination);
    }

    @SuppressWarnings("deprecation")
    private void verifyPackage(Context context, File apk) throws IOException, PackageManager.NameNotFoundException {
        PackageManager manager = context.getPackageManager();
        int flags = Build.VERSION.SDK_INT >= 28 ? PackageManager.GET_SIGNING_CERTIFICATES : PackageManager.GET_SIGNATURES;
        PackageInfo installed = manager.getPackageInfo(context.getPackageName(), flags);
        PackageInfo candidate = manager.getPackageArchiveInfo(apk.getAbsolutePath(), flags);
        if (candidate == null || !installed.packageName.equals(candidate.packageName)
                || versionCode(candidate) != versionCode || versionCode <= versionCode(installed)) {
            throw new IOException("Not a newer X1E APK");
        }
        Signature[] installedSigners = signers(installed);
        Signature[] candidateSigners = signers(candidate);
        if (installedSigners == null || installedSigners.length == 0 || candidateSigners == null
                || !new HashSet<>(Arrays.asList(installedSigners)).equals(new HashSet<>(Arrays.asList(candidateSigners)))) {
            throw new IOException("APK signing certificate mismatch");
        }
    }

    @SuppressWarnings("deprecation")
    static long versionCode(PackageInfo info) {
        return Build.VERSION.SDK_INT >= 28 ? info.getLongVersionCode() : info.versionCode;
    }

    @SuppressWarnings("deprecation")
    private static Signature[] signers(PackageInfo info) {
        if (Build.VERSION.SDK_INT < 28) return info.signatures;
        return info.signingInfo == null ? null : info.signingInfo.getApkContentsSigners();
    }

    private static JSONObject asset(JSONArray assets, String name) throws JSONException {
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.getJSONObject(i);
            if (name.equals(asset.optString("name")) && "uploaded".equals(asset.optString("state"))) return asset;
        }
        return null;
    }

    private static URL downloadUrl(JSONObject asset) throws IOException, JSONException {
        URL url = new URL(asset.getString("browser_download_url"));
        String prefix = "/" + REPOSITORY + "/releases/download/";
        if (!"github.com".equalsIgnoreCase(url.getHost())
                || !url.getPath().regionMatches(true, 0, prefix, 0, prefix.length())) {
            throw new IOException("Unexpected release asset URL");
        }
        return url;
    }

    private static JSONObject readJson(URL url, int limit, boolean allowMissing) throws IOException, JSONException {
        HttpURLConnection connection = open(url);
        try {
            int status = connection.getResponseCode();
            if (allowMissing && status == HttpURLConnection.HTTP_NOT_FOUND) return null;
            if (status != HttpURLConnection.HTTP_OK) throw new IOException("Update check returned HTTP " + status);
            try (InputStream input = connection.getInputStream()) {
                ByteArrayOutputStream output = new ByteArrayOutputStream();
                byte[] buffer = new byte[4096];
                int count;
                while ((count = read(input, buffer)) != -1) {
                    if (output.size() + count > limit) throw new IOException("Update metadata exceeds its size limit");
                    output.write(buffer, 0, count);
                }
                return new JSONObject(new String(output.toByteArray(), StandardCharsets.UTF_8));
            }
        } finally {
            connection.disconnect();
        }
    }

    private static int read(InputStream input, byte[] buffer) throws IOException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
        return input.read(buffer);
    }

    private static HttpURLConnection open(URL url) throws IOException {
        for (int redirects = 0; redirects <= 5; redirects++) {
            String host = url.getHost().toLowerCase(Locale.ROOT);
            if (!"https".equals(url.getProtocol()) || url.getUserInfo() != null
                    || !(host.equals("github.com") || host.equals("api.github.com") || host.endsWith(".githubusercontent.com"))) {
                throw new IOException("Unexpected update host");
            }
            HttpURLConnection connection = (HttpURLConnection) url.openConnection();
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(10000);
            connection.setReadTimeout(15000);
            connection.setRequestProperty("User-Agent", "X1E-Android");
            if (host.equals("api.github.com")) connection.setRequestProperty("Accept", "application/vnd.github+json");
            try {
                int status = connection.getResponseCode();
                if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) return connection;
                String location = connection.getHeaderField("Location");
                if (location == null) throw new IOException("Missing release redirect");
                url = new URL(url, location);
            } catch (IOException error) {
                connection.disconnect();
                throw error;
            }
            connection.disconnect();
        }
        throw new IOException("Too many release redirects");
    }
}
