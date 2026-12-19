package com.nexusmp.client.ui

import android.opengl.GLSurfaceView
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import com.nexusmp.client.bridge.NexusNativeBridge
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * Hardware-accelerated OpenGL ES 3.2 native 3D viewport layered seamlessly beneath
 * the Compose HUD, Touch Controls, Chatbox, and Radial Menu overlays.
 */
@Composable
fun Game3DSurface(modifier: Modifier = Modifier) {
    AndroidView(
        modifier = modifier,
        factory = { ctx ->
            GLSurfaceView(ctx).apply {
                setEGLContextClientVersion(3)
                setEGLConfigChooser(8, 8, 8, 8, 24, 0)
                setZOrderOnTop(false)
                setZOrderMediaOverlay(false)
                setRenderer(object : GLSurfaceView.Renderer {
                    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                        NexusNativeBridge.nativeGlesInit()
                    }

                    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                        NexusNativeBridge.nativeGlesResize(width, height)
                    }

                    override fun onDrawFrame(gl: GL10?) {
                        NexusNativeBridge.nativeGlesRenderFrame()
                    }
                })
                renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
            }
        }
    )
}
