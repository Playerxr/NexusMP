package com.nexusmp.client

import android.content.Context
import android.util.Log
import java.io.File

/**
 * Extracts bundled MTA-Blue profiles, acl.xml, mtaserver.conf, and Lua 5.4 resources
 * from APK root assets (`assets/profiles`, `assets/resources`, `assets/acl.xml`,
 * `assets/mtaserver.conf`) into the app's private sandbox (`filesDir/nexus_data`).
 */
object AssetExtractor {
    private const val TAG = "NexusMP-Assets"

    fun ensureExtracted(context: Context): File {
        val targetRoot = File(context.filesDir, "nexus_data")
        targetRoot.mkdirs()

        val roots = listOf("profiles", "resources", "acl.xml", "mtaserver.conf")
        for (entry in roots) {
            try {
                copyAssetEntry(context, entry, File(targetRoot, entry))
            } catch (e: Exception) {
                Log.e(TAG, "Failed extracting asset '$entry': ${e.message}", e)
            }
        }
        Log.i(TAG, "Extracted NexusMP server/client data into ${targetRoot.absolutePath}")
        return targetRoot
    }

    private fun copyAssetEntry(context: Context, assetPath: String, dest: File) {
        val children = context.assets.list(assetPath)
        if (children != null && children.isNotEmpty()) {
            dest.mkdirs()
            for (child in children) {
                copyAssetEntry(context, "$assetPath/$child", File(dest, child))
            }
        } else {
            dest.parentFile?.mkdirs()
            context.assets.open(assetPath).use { input ->
                dest.outputStream().use { output ->
                    input.copyTo(output)
                }
            }
        }
    }
}
