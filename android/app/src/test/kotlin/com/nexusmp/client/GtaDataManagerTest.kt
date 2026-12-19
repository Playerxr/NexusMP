package com.nexusmp.client

import com.nexusmp.client.data.GtaDataManager
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.file.Files
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class GtaDataManagerTest {

    private fun buildZipBytes(entries: Map<String, ByteArray>): ByteArray {
        val baos = ByteArrayOutputStream()
        ZipOutputStream(baos).use { zos ->
            for ((name, data) in entries) {
                zos.putNextEntry(ZipEntry(name))
                zos.write(data)
                zos.closeEntry()
            }
        }
        return baos.toByteArray()
    }

    @Test
    fun extractsValidArchivePreservingFilesSubtree() = runBlocking {
        val tempDir = Files.createTempDirectory("nexus_zip_ok_").toFile()
        try {
            val zipBytes = buildZipBytes(
                mapOf(
                    "files/data/gta.dat" to "IDE DATA\\MAPS\\LA\\LAe2.IDE\n".toByteArray(),
                    "files/data/handling.cfg" to "; synthetic\n".toByteArray()
                )
            )
            val count = GtaDataManager.extractZipStreamSafely(ByteArrayInputStream(zipBytes), tempDir)
            assertEquals(2, count)
            assertTrue(File(tempDir, "files/data/gta.dat").exists())
            assertTrue(File(tempDir, "files/data/handling.cfg").exists())
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun rejectsZipSlipTraversalEntry() = runBlocking {
        val tempDir = Files.createTempDirectory("nexus_zip_slip_").toFile()
        try {
            val maliciousZip = buildZipBytes(
                mapOf("../outside_escape.txt" to "blocked".toByteArray())
            )
            try {
                GtaDataManager.extractZipStreamSafely(ByteArrayInputStream(maliciousZip), tempDir)
                fail("Zip-Slip traversal entry must throw SecurityException")
            } catch (_: SecurityException) {
                // Expected
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }
}
