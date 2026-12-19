package com.nexusmp.client

import android.content.Context
import java.io.File

/**
 * Extracts bundled MTA-Blue profiles, acl.xml, mtaserver.conf, and Lua 5.4 resources
 * from APK assets into the app's private sandbox (`filesDir/nexus_data`) for C++20 native access.
 */
object AssetExtractor {
    fun ensureExtracted(context: Context): File {
        val targetRoot = File(context.filesDir, "nexus_data")
        copyAssetTree(context, "nexus_data", targetRoot)
        return targetRoot
    }

    private fun copyAssetTree(context: Context, assetPath: String, dest: File) {
        val children = context.assets.list(assetPath) ?: emptyArray()
        if (children.isEmpty()) {
            dest.parentFile?.mkdirs()
            context.assets.open(assetPath).use { input ->
                dest.outputStream().use { output ->
                    input.copyTo(output)
                }
            }
        } else {
            dest.mkdirs()
            for (child in children) {
                copyAssetTree(context, "$assetPath/$child", File(dest, child))
            }
        }
    }
}
