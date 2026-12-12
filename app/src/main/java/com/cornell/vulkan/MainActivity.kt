package com.cornell.vulkan

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.provider.MediaStore
import android.view.WindowManager
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.*
import com.cornell.vulkan.ui.CornellOledTheme
import com.cornell.vulkan.ui.RenderParams
import com.cornell.vulkan.ui.TracerScreen
import kotlinx.coroutines.delay

class MainActivity : ComponentActivity() {
    private val importLauncher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@registerForActivityResult
        runCatching {
            val name = uri.lastPathSegment ?: "mesh.obj"
            val ext = if (name.endsWith(".glb", ignoreCase = true)) "glb" else "obj"
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() } ?: return@runCatching
            val ok = EngineBridge.nativeImportMesh(ext, bytes)
            EngineBridge.refreshTelemetry()
            Toast.makeText(this, if (ok) "Imported $ext" else "Import failed (see LOG)", Toast.LENGTH_SHORT).show()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        EngineBridge.nativeInit(assets, filesDir.absolutePath)
        EngineBridge.refreshTelemetry()

        val prefs = getSharedPreferences("cornell_vulkan_prefs", Context.MODE_PRIVATE)

        setContent {
            CornellOledTheme {
                var params by remember { mutableStateOf(RenderParams.fromJson(prefs.getString("last_params", null))) }
                val status by EngineBridge.status.collectAsState()

                // Scoped KEEP_SCREEN_ON + Android 15 thermal guard + telemetry poll
                LaunchedEffect(status.isRendering) {
                    if (status.isRendering) {
                        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                    } else {
                        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                    }
                    while (status.isRendering) {
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                            val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
                            val throttled = pm.currentThermalStatus >= PowerManager.THERMAL_STATUS_SEVERE
                            EngineBridge.nativeSetThermalThrottled(throttled)
                        }
                        EngineBridge.refreshTelemetry()
                        delay(200)
                    }
                }

                TracerScreen(
                    params = params,
                    onParamsChange = {
                        params = it
                        prefs.edit().putString("last_params", it.toJson()).apply()
                    },
                    onExportPNG = {
                        val png = EngineBridge.exportPNG()
                        if (png != null) {
                            saveToMediaStore("Pictures/CornellVulkan", "cornell_${System.currentTimeMillis()}.png", "image/png", png)
                        } else {
                            Toast.makeText(this, "Render first before exporting PNG", Toast.LENGTH_SHORT).show()
                        }
                    },
                    onImportMesh = {
                        importLauncher.launch(arrayOf("*/*"))
                    },
                    onExportScene = {
                        val obj = EngineBridge.nativeExportOBJ()
                        saveToMediaStore("Documents/CornellVulkan", "scene_${System.currentTimeMillis()}.obj", "text/plain", obj.toByteArray())
                    },
                    onExportLog = { logTxt ->
                        saveToMediaStore("Documents/CornellVulkan", "cornell_${System.currentTimeMillis()}.log", "text/plain", logTxt.toByteArray())
                    }
                )
            }
        }
    }

    private fun saveToMediaStore(relPath: String, fileName: String, mime: String, bytes: ByteArray) {
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, fileName)
            put(MediaStore.MediaColumns.MIME_TYPE, mime)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                put(MediaStore.MediaColumns.RELATIVE_PATH, relPath)
            }
        }
        val table = if (mime.startsWith("image/")) MediaStore.Images.Media.EXTERNAL_CONTENT_URI else MediaStore.Files.getContentUri("external")
        val uri = contentResolver.insert(table, values)
        if (uri != null) {
            contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
            Toast.makeText(this, "Saved $fileName", Toast.LENGTH_SHORT).show()
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        EngineBridge.nativeShutdown()
    }
}
