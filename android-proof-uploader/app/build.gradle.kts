apply(plugin = "com.android.application")

android {
    namespace = "com.badgesystem.proofuploader"
    compileSdk = 36

    defaultConfig {
        applicationId = "com.badgesystem.proofuploader"
        minSdk = 29
        targetSdk = 36
        versionCode = 1
        versionName = "1.0"
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    // 故意不引入 AndroidX、Compose、Retrofit、相机或扫码框架。
}
