package dev.bagi.engine;

import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;

/**
 * The activity of every game: SDL's own, with the game's library named by the manifest (meta-data dev.bagi.library, written by
 * tools/mobile/android_apk.py) instead of SDL's fixed "main", so every game keeps the library name of its CMake target.
 */
public class BagiActivity extends SDLActivity {
    private static final String LIBRARY_KEY = "dev.bagi.library";

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "SDL3_image", gameLibrary()};
    }

    private String gameLibrary() {
        try {
            ApplicationInfo info = getPackageManager().getApplicationInfo(getPackageName(), PackageManager.GET_META_DATA);
            Bundle data = info.metaData;
            if (data != null && data.getString(LIBRARY_KEY) != null) {
                return data.getString(LIBRARY_KEY);
            }
        } catch (PackageManager.NameNotFoundException ignored) {
            // The own package is always there; SDL then reports the missing library by name
        }
        return "main";
    }
}
