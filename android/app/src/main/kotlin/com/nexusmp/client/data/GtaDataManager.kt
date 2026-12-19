package com.nexusmp.client.data

import android.content.Context
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.BufferedInputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.ZipInputStream

data class DataTransferProgress(
    val phase: String = "INACTIF",
    val message: String = "",
    val progressFraction: Float = 0f,
    val bytesProcessed: Long = 0L,
    val totalBytes: Long = -1L,
    val filesExtracted: Int = 0,
    val isRunning: Boolean = false,
    val isError: Boolean = false
)

/**
 * Gestionnaire open-source des données locales utilisateur GTA:SA et packs serveur :
 *  - Extraction ZIP sécurisée (protection anti Zip-Slip) depuis un fichier local ou un Uri SAF.
 *  - Téléchargement automatique + extraction depuis une URL HTTP/HTTPS fournie par l'utilisateur
 *    ou son serveur (ex: serveur LAN local pour transférer son propre files.zip légal).
 *  - Vérification SHA-256 optionnelle.
 *  - Aucune URL propriétaire ou ressource protégée n'est codée en dur.
 */
object GtaDataManager {

    private const val IO_BUFFER_BYTES = 64 * 1024

    /**
     * Recherche un fichier files.zip déjà déposé manuellement dans les dossiers privés de l'app.
     */
    fun findLocalBundledZip(targetDataDir: File): File? {
        val candidates = listOf(
            File(targetDataDir, "files.zip"),
            File(targetDataDir.parentFile ?: targetDataDir, "files.zip")
        )
        return candidates.firstOrNull { it.exists() && it.isFile && it.length() > 1024L }
    }

    /**
     * Extrait en toute sécurité un flux ZIP dans `destDir` (protection stricte anti Zip-Slip).
     */
    suspend fun extractZipStreamSafely(
        input: InputStream,
        destDir: File,
        onProgress: (DataTransferProgress) -> Unit = {}
    ): Int = withContext(Dispatchers.IO) {
        destDir.mkdirs()
        val canonicalDest = destDir.canonicalPath + File.separator
        var extractedFiles = 0
        var totalBytesWritten = 0L
        val buffer = ByteArray(IO_BUFFER_BYTES)

        ZipInputStream(BufferedInputStream(input, IO_BUFFER_BYTES)).use { zis ->
            while (true) {
                currentCoroutineContext().ensureActive()
                val entry = zis.nextEntry ?: break
                val normalizedName = entry.name.replace('\\', '/').trimStart('/')
                if (normalizedName.isEmpty() || normalizedName.split('/').any { it == ".." }) {
                    throw SecurityException("Chemin ZIP dangereux bloqué (Zip-Slip) : ${entry.name}")
                }

                val outFile = File(destDir, normalizedName)
                val canonicalOut = outFile.canonicalPath
                if (!canonicalOut.startsWith(canonicalDest) && canonicalOut != destDir.canonicalPath) {
                    throw SecurityException("Sortie hors du dossier cible bloquée : ${entry.name}")
                }

                if (entry.isDirectory) {
                    outFile.mkdirs()
                } else {
                    outFile.parentFile?.mkdirs()
                    FileOutputStream(outFile).use { fos ->
                        while (true) {
                            val read = zis.read(buffer)
                            if (read <= 0) break
                            fos.write(buffer, 0, read)
                            totalBytesWritten += read
                        }
                    }
                    extractedFiles += 1
                    if (extractedFiles % 8 == 0 || extractedFiles <= 5) {
                        val mb = totalBytesWritten / (1024.0 * 1024.0)
                        onProgress(
                            DataTransferProgress(
                                phase = "EXTRACTION",
                                message = "Extraction : $extractedFiles fichiers (${String.format("%.1f", mb)} Mo) — ${outFile.name}",
                                progressFraction = -1f,
                                bytesProcessed = totalBytesWritten,
                                filesExtracted = extractedFiles,
                                isRunning = true
                            )
                        )
                    }
                }
                zis.closeEntry()
            }
        }
        extractedFiles
    }

    /**
     * Importe et extrait un fichier .zip choisi par l'utilisateur via le sélecteur Android (SAF).
     */
    suspend fun importAndExtractUri(
        context: Context,
        zipUri: Uri,
        destDir: File,
        onProgress: (DataTransferProgress) -> Unit
    ): Result<Int> = withContext(Dispatchers.IO) {
        runCatching {
            onProgress(
                DataTransferProgress(
                    phase = "EXTRACTION",
                    message = "Ouverture de l'archive sélectionnée...",
                    isRunning = true
                )
            )
            val stream = context.contentResolver.openInputStream(zipUri)
                ?: throw IllegalStateException("Impossible d'ouvrir le fichier sélectionné.")
            stream.use {
                val count = extractZipStreamSafely(it, destDir, onProgress)
                onProgress(
                    DataTransferProgress(
                        phase = "PRET",
                        message = "Extraction terminée ($count fichiers extraits dans ${destDir.name}).",
                        progressFraction = 1f,
                        filesExtracted = count,
                        isRunning = false
                    )
                )
                count
            }
        }.onFailure { err ->
            onProgress(
                DataTransferProgress(
                    phase = "ERREUR",
                    message = "Échec extraction ZIP : ${err.message ?: err.javaClass.simpleName}",
                    isRunning = false,
                    isError = true
                )
            )
        }
    }

    /**
     * Extrait un fichier .zip déjà présent sur le stockage local.
     */
    suspend fun extractLocalZipFile(
        zipFile: File,
        destDir: File,
        onProgress: (DataTransferProgress) -> Unit
    ): Result<Int> = withContext(Dispatchers.IO) {
        runCatching {
            FileInputStream(zipFile).use { fis ->
                val count = extractZipStreamSafely(fis, destDir, onProgress)
                onProgress(
                    DataTransferProgress(
                        phase = "PRET",
                        message = "Archive locale extraite ($count fichiers).",
                        progressFraction = 1f,
                        filesExtracted = count,
                        isRunning = false
                    )
                )
                count
            }
        }.onFailure { err ->
            onProgress(
                DataTransferProgress(
                    phase = "ERREUR",
                    message = "Échec extraction locale : ${err.message}",
                    isRunning = false,
                    isError = true
                )
            )
        }
    }

    /**
     * Télécharge automatiquement une archive .zip depuis une URL HTTP/HTTPS fournie par
     * l'utilisateur (ex: son propre serveur LAN ou serveur MTA), vérifie éventuellement son
     * SHA-256, puis l'extrait automatiquement dans `destDir`.
     */
    suspend fun downloadAndExtractArchive(
        archiveUrl: String,
        destDir: File,
        expectedSha256Hex: String = "",
        onProgress: (DataTransferProgress) -> Unit
    ): Result<Int> = withContext(Dispatchers.IO) {
        val cleanedUrl = archiveUrl.trim()
        if (!cleanedUrl.startsWith("http://") && !cleanedUrl.startsWith("https://")) {
            val err = IllegalArgumentException("L'URL doit commencer par http:// ou https://")
            onProgress(
                DataTransferProgress(
                    phase = "ERREUR",
                    message = err.message ?: "URL invalide",
                    isRunning = false,
                    isError = true
                )
            )
            return@withContext Result.failure(err)
        }

        val tempZip = File(destDir.parentFile ?: destDir, "download_pack.tmp.zip")
        runCatching {
            destDir.mkdirs()
            onProgress(
                DataTransferProgress(
                    phase = "TELECHARGEMENT",
                    message = "Connexion à $cleanedUrl...",
                    isRunning = true
                )
            )

            val conn = (URL(cleanedUrl).openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = true
                connectTimeout = 15_000
                readTimeout = 30_000
                requestMethod = "GET"
                setRequestProperty("User-Agent", "NexusMP-MTA-Android/0.3")
            }

            try {
                val code = conn.responseCode
                if (code !in 200..299) {
                    throw IllegalStateException("HTTP $code lors du téléchargement")
                }

                val totalBytes = conn.contentLengthLong
                val digest = if (expectedSha256Hex.isNotBlank()) MessageDigest.getInstance("SHA-256") else null
                val buffer = ByteArray(IO_BUFFER_BYTES)
                var downloaded = 0L
                var lastReportMs = 0L

                conn.inputStream.use { input ->
                    FileOutputStream(tempZip).use { output ->
                        while (true) {
                            currentCoroutineContext().ensureActive()
                            val n = input.read(buffer)
                            if (n <= 0) break
                            output.write(buffer, 0, n)
                            digest?.update(buffer, 0, n)
                            downloaded += n

                            val now = System.currentTimeMillis()
                            if (now - lastReportMs >= 200L) {
                                lastReportMs = now
                                val frac = if (totalBytes > 0L) (downloaded.toFloat() / totalBytes.toFloat()).coerceIn(0f, 1f) else -1f
                                val dlMb = downloaded / (1024.0 * 1024.0)
                                val totStr = if (totalBytes > 0L) {
                                    " / ${String.format("%.1f", totalBytes / (1024.0 * 1024.0))} Mo"
                                } else {
                                    ""
                                }
                                onProgress(
                                    DataTransferProgress(
                                        phase = "TELECHARGEMENT",
                                        message = "Téléchargement : ${String.format("%.1f", dlMb)} Mo$totStr",
                                        progressFraction = frac,
                                        bytesProcessed = downloaded,
                                        totalBytes = totalBytes,
                                        isRunning = true
                                    )
                                )
                            }
                        }
                    }
                }

                if (digest != null) {
                    val actualHex = digest.digest().joinToString("") { "%02x".format(it) }
                    if (!actualHex.equals(expectedSha256Hex.trim(), ignoreCase = true)) {
                        throw SecurityException("Empreinte SHA-256 invalide (attendu=${expectedSha256Hex.take(12)}..., reçu=${actualHex.take(12)}...)")
                    }
                }
            } finally {
                conn.disconnect()
            }

            onProgress(
                DataTransferProgress(
                    phase = "EXTRACTION",
                    message = "Téléchargement terminé, extraction automatique en cours...",
                    progressFraction = -1f,
                    isRunning = true
                )
            )

            val extractedCount = FileInputStream(tempZip).use { fis ->
                extractZipStreamSafely(fis, destDir, onProgress)
            }
            tempZip.delete()

            onProgress(
                DataTransferProgress(
                    phase = "PRET",
                    message = "Téléchargement & extraction terminés ($extractedCount fichiers).",
                    progressFraction = 1f,
                    filesExtracted = extractedCount,
                    isRunning = false
                )
            )
            extractedCount
        }.onFailure { err ->
            tempZip.delete()
            onProgress(
                DataTransferProgress(
                    phase = "ERREUR",
                    message = "Échec téléchargement auto : ${err.message ?: err.javaClass.simpleName}",
                    isRunning = false,
                    isError = true
                )
            )
        }
    }
}
