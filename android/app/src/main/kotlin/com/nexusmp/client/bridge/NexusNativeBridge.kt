package com.nexusmp.client.bridge

/**
 * Thread-safe JNI façade over libnexus_android.so (C++20 Core Engine, UDP Net, Lua 5.4, Radial Engine).
 */
object NexusNativeBridge {
    init {
        System.loadLibrary("nexus_android")
    }

    external fun nativeInit(resourcesPath: String)
    external fun nativeConnect(host: String, port: Int, playerName: String, roleToken: String = ""): Boolean
    external fun nativeDisconnect()
    external fun nativeTick(dtSec: Float, moveJoyX: Float, moveJoyY: Float, camYawRad: Float)
    external fun nativeOpenContextualRadial(): Boolean
    external fun nativeUpdateRadialTouch(dxNorm: Float, dyNorm: Float): Int
    external fun nativeCommitRadialTouch(): Boolean
    external fun nativeGetUiSnapshotJson(): String
}
