package com.nexusmp.client.bridge

/**
 * Thread-safe JNI façade over libnexus_android.so (C++20 Core Engine, Embedded DedicatedServer,
 * UDP Net, Lua 5.4 Sandbox, Radial Engine & OpenGL ES 3.2 3D Renderer).
 */
object NexusNativeBridge {
    init {
        System.loadLibrary("nexus_android")
    }

    external fun nativeInit(resourcesPath: String)
    external fun nativeStartLocalServerAndConnect(
        profilePath: String,
        resourcesDir: String,
        playerName: String,
        roleToken: String
    ): Boolean

    external fun nativeConnect(host: String, port: Int, playerName: String, roleToken: String = ""): Boolean
    external fun nativeDisconnect()
    external fun nativeTick(
        dtSec: Float,
        moveJoyX: Float,
        moveJoyY: Float,
        camYawRad: Float,
        camPitchRad: Float,
        sprint: Boolean
    )

    external fun nativeExitVehicle()
    external fun nativeTriggerPrimaryAction(): Boolean
    external fun nativeOpenContextualRadial(): Boolean
    external fun nativeUpdateRadialTouch(dxNorm: Float, dyNorm: Float): Int
    external fun nativeCommitRadialTouch(): Boolean
    external fun nativeCloseRadial()
    external fun nativeSendChatOrCommand(text: String)
    external fun nativeTriggerServerEvent(eventName: String, arg: String)
    external fun nativeGetUiSnapshotJson(): String

    // OpenGL ES 3.2 render thread callbacks (invoked by GLSurfaceView.Renderer)
    external fun nativeGlesInit()
    external fun nativeGlesResize(width: Int, height: Int)
    external fun nativeGlesRenderFrame()
}
