package dev.bagi.engine;

import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;

/**
 * The activity of every game: SDL's own, with the game's library named by the manifest (meta-data dev.bagi.library, written by
 * tools/mobile/android_apk.py) instead of SDL's fixed "main", so every game keeps the library name of its CMake target. A debuggable
 * build takes the engine's arguments from the start intent (`am start --esa dev.bagi.args a,b`), so a check can switch on what a test
 * flag does; any other build has none, since any app may start the activity.
 */
public class BagiActivity extends SDLActivity {
    private static final String LIBRARY_KEY = "dev.bagi.library";
    private static final String ARGUMENTS_KEY = "dev.bagi.args";

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "SDL3_image", gameLibrary()};
    }

    @Override
    protected String[] getArguments() {
        boolean debuggable = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        String[] arguments = getIntent() != null ? getIntent().getStringArrayExtra(ARGUMENTS_KEY) : null;
        return debuggable && arguments != null ? arguments : new String[0];
    }

    // SDL asks for the orientation of the window's size, over the manifest's: an APK packed for every orientation keeps its own
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        try {
            if (getPackageManager().getActivityInfo(getComponentName(), 0).screenOrientation == ActivityInfo.SCREEN_ORIENTATION_FULL_SENSOR) {
                return;
            }
        } catch (PackageManager.NameNotFoundException ignored) {
            // The own activity is always there
        }
        super.setOrientationBis(w, h, resizable, hint);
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
