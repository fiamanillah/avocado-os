# Keep kotlinx.serialization serializers and DTOs
-keepattributes *Annotation*, InnerClasses
-dontnote kotlinx.serialization.SerializationKt
-keep,includedescriptorclasses class com.avocado.companion.data.sync.**$$serializer { *; }
-keepclassmembers class com.avocado.companion.data.sync.** {
    *** Companion;
}
-keep,includedescriptorclasses class com.avocado.companion.data.remote.**$$serializer { *; }
-keepclassmembers class com.avocado.companion.data.remote.** {
    *** Companion;
}

# Keep Room database, DAOs, and entities
-keep class * extends androidx.room.RoomDatabase
-keep @androidx.room.Entity class * { *; }
-keep @androidx.room.Dao interface * { *; }

# OkHttp / Conscrypt optional refs
-dontwarn okhttp3.**
-dontwarn okio.**
-dontwarn org.conscrypt.**
-dontwarn org.bouncycastle.**
-dontwarn org.openjsse.**
