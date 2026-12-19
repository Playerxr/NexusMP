plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

val releaseKeystorePath: String? = System.getenv("NEXUS_KEYSTORE_PATH")
val releaseKeystorePassword: String? = System.getenv("NEXUS_KEYSTORE_PASSWORD")
val releaseKeyAlias: String? = System.getenv("NEXUS_KEY_ALIAS")
val releaseKeyPassword: String? = System.getenv("NEXUS_KEY_PASSWORD")
val hasReleaseSigning: Boolean =
    !releaseKeystorePath.isNullOrBlank() &&
    !releaseKeystorePassword.isNullOrBlank() &&
    !releaseKeyAlias.isNullOrBlank() &&
    !releaseKeyPassword.isNullOrBlank() &&
    file(releaseKeystorePath).exists()

val generatedNexusAssetsDir = layout.buildDirectory.dir("generated/nexusAssets")

val syncNexusServerAssets by tasks.registering(Copy::class) {
    val repoRoot = rootProject.projectDir.parentFile
    into(generatedNexusAssetsDir.map { it.dir("nexus_data") })
    from(File(repoRoot, "profiles")) { into("profiles") }
    from(File(repoRoot, "resources")) { into("resources") }
    from(File(repoRoot, "acl.xml"))
    from(File(repoRoot, "mtaserver.conf"))
}

android {
    namespace = "com.nexusmp.client"
    compileSdk = 35
    ndkVersion = "27.1.12297006"

    defaultConfig {
        applicationId = "com.nexusmp.client"
        minSdk = 26
        targetSdk = 35
        versionCode = (System.getenv("NEXUS_VERSION_CODE")?.toIntOrNull()) ?: 2
        versionName = System.getenv("NEXUS_VERSION_NAME") ?: "0.2.0-dev"

        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-Wall", "-Wextra")
                arguments += listOf("-DANDROID_STL=c++_shared")
            }
        }
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(syncNexusServerAssets)
        }
    }

    signingConfigs {
        if (hasReleaseSigning) {
            create("release") {
                storeFile = file(releaseKeystorePath!!)
                storePassword = releaseKeystorePassword
                keyAlias = releaseKeyAlias
                keyPassword = releaseKeyPassword
            }
        }
    }

    buildTypes {
        debug {
            applicationIdSuffix = ".dev"
            versionNameSuffix = "-dev"
        }
        release {
            isMinifyEnabled = false
            if (hasReleaseSigning) {
                signingConfig = signingConfigs.getByName("release")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildFeatures {
        compose = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }
}

tasks.named("preBuild") {
    dependsOn(syncNexusServerAssets)
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation(platform("androidx.compose:compose-bom:2024.11.00"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.games:games-activity:3.0.5")

    testImplementation("junit:junit:4.13.2")
}
