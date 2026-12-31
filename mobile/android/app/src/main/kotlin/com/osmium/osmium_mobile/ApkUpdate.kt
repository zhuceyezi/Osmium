package com.osmium.osmium_mobile

import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.Settings
import androidx.core.content.FileProvider
import androidx.core.content.pm.PackageInfoCompat
import io.flutter.plugin.common.BinaryMessenger
import io.flutter.plugin.common.MethodChannel
import java.io.File
import java.io.IOException
import java.net.URL
import java.security.MessageDigest
import javax.net.ssl.HttpsURLConnection

class UpdateProvider : FileProvider()

internal class ApkUpdate(private val activity: MainActivity, messenger: BinaryMessenger) {
    private val channel = MethodChannel(messenger, "osmium/aleafy-update")
    @Volatile private var cancelled = false
    private var busy = false

    init {
        channel.setMethodCallHandler { call, result ->
            when (call.method) {
                "cancel" -> {
                    cancelled = true
                    result.success(null)
                }
                "install" -> {
                    if (busy) {
                        result.error("busy", null, null)
                        return@setMethodCallHandler
                    }
                    if (!activity.packageManager.canRequestPackageInstalls()) {
                        if (call.argument<Boolean>("resuming") == true) {
                            result.success(false)
                            return@setMethodCallHandler
                        }
                        activity.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:" + activity.packageName)))
                        result.success(false)
                        return@setMethodCallHandler
                    }
                    busy = true
                    cancelled = false
                    kotlin.concurrent.thread(name = "apk-update") {
                        val apk = runCatching {
                            prepare(call.argument<Map<String, Any>>("full")!!,
                                call.argument("delta"), call.argument<Int>("build")!!)
                        }.getOrNull()
                        activity.runOnUiThread {
                            busy = false
                            if (apk == null || cancelled || activity.isDestroyed || activity.isFinishing) {
                                result.error("failed", null, null)
                            } else {
                                try {
                                    val uri = FileProvider.getUriForFile(activity, activity.packageName + ".updates", apk)
                                    activity.startActivity(Intent(Intent.ACTION_VIEW)
                                        .setDataAndType(uri, "application/vnd.android.package-archive")
                                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
                                    result.success(true)
                                } catch (_: Exception) {
                                    result.error("installer", null, null)
                                }
                            }
                        }
                    }
                }
                else -> result.notImplemented()
            }
        }
    }

    private fun checkActive() {
        if (cancelled || activity.isDestroyed) throw IOException("Cancelled")
    }

    @Suppress("DEPRECATION")
    private fun prepare(full: Map<String, Any>, delta: Map<String, Any>?, build: Int): File {
        val dir = File(activity.cacheDir, "updates").apply { mkdirs() }
        val apk = File(dir, "update.apk")
        val size = full["size"] as Int
        if (!verified(apk, full)) {
            val patched = delta != null && runCatching {
                val patch = File(dir, "update.part")
                try {
                    download(delta, patch)
                    require(verified(patch, delta))
                    applyDelta(File(activity.applicationInfo.sourceDir), patch, apk, size, ::checkActive)
                    verified(apk, full)
                } finally { patch.delete() }
            }.getOrDefault(false)
            if (!patched) {
                checkActive()
                download(full, apk)
                require(verified(apk, full))
            }
        }
        checkActive()
        val pm = activity.packageManager
        val current = pm.getPackageInfo(activity.packageName, PackageManager.GET_SIGNATURES)
        val next = requireNotNull(pm.getPackageArchiveInfo(apk.path, PackageManager.GET_SIGNATURES))
        require(next.packageName == current.packageName && PackageInfoCompat.getLongVersionCode(next) == build.toLong()
            && build > PackageInfoCompat.getLongVersionCode(current)
            && !current.signatures.isNullOrEmpty() && current.signatures.contentEquals(next.signatures))
        return apk
    }

    private fun verified(file: File, asset: Map<String, Any>): Boolean {
        if (!file.isFile || file.length() != (asset["size"] as Int).toLong()) return false
        val digest = MessageDigest.getInstance("SHA-256")
        file.inputStream().use { input ->
            val buffer = ByteArray(65536)
            while (true) {
                checkActive()
                val n = input.read(buffer)
                if (n < 0) break
                digest.update(buffer, 0, n)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) } == asset["hash"]
    }

    private fun download(asset: Map<String, Any>, file: File) {
        var url = URL(asset["url"] as String)
        val size = asset["size"] as Int
        repeat(5) {
            checkActive()
            require(url.protocol == "https" && url.port in listOf(-1, 443) && url.userInfo == null &&
                url.host in setOf("github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"))
            val connection = url.openConnection() as HttpsURLConnection
            try {
                connection.instanceFollowRedirects = false
                connection.connectTimeout = 15000
                connection.readTimeout = 30000
                connection.setRequestProperty("Accept-Encoding", "identity")
                if (connection.responseCode in listOf(301, 302, 303, 307, 308)) {
                    url = URL(url, requireNotNull(connection.getHeaderField("Location")))
                    return@repeat
                }
                require(connection.responseCode == 200)
                connection.inputStream.use { input ->
                    file.outputStream().use { output ->
                        val buffer = ByteArray(65536)
                        var received = 0
                        var last = -1
                        while (true) {
                            checkActive()
                            val n = input.read(buffer)
                            if (n < 0) break
                            received += n
                            require(received <= size)
                            output.write(buffer, 0, n)
                            val percent = (received * 100L / size).toInt()
                            if (percent != last) {
                                last = percent
                                activity.runOnUiThread { channel.invokeMethod("progress", percent) }
                            }
                        }
                        require(received == size)
                    }
                }
                return
            } finally { connection.disconnect() }
        }
        throw IOException("Too many redirects")
    }
}
