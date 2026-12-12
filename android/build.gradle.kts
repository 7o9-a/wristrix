// The Android plugin brings its own Kotlin, which is older than what PebbleKit was built with
buildscript { dependencies { classpath("org.jetbrains.kotlin:kotlin-gradle-plugin:2.4.21") } }

plugins { id("com.android.application") version "9.5.3" apply false }
