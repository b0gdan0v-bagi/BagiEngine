package dev.bagi.engine;

import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.view.WindowInsets;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/**
 * The activity of every game: SDL's own, with the game's library named by the manifest (meta-data dev.bagi.library, written by
 * tools/mobile/android_apk.py) instead of SDL's fixed "main", so every game keeps the library name of its CMake target. A debuggable
 * build takes the engine's arguments from the start intent (`am start --esa dev.bagi.args a,b`), so a check can switch on what a test
 * flag does; any other build has none, since any app may start the activity. In an APK with the editor (meta-data dev.bagi.editor) the
 * activity tells the engine how much the on-screen keyboard covers, and the system leaves the window where it is.
 */
public class BagiActivity extends SDLActivity {
    private static final String LIBRARY_KEY = "dev.bagi.library";
    private static final String ARGUMENTS_KEY = "dev.bagi.args";
    private static final String EDITOR_KEY = "dev.bagi.editor";

    // Pixels of the window's bottom under the on-screen keyboard, 0 where the system pans the window instead. The engine reads it over JNI
    public static volatile int keyboardInset;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        keyboardInset = 0;
        // The editor makes room itself, so a pan on top would move the field twice. Below API 30 the keyboard's height is not told and the
        // pan stays; SDL leaves mLayout null when its libraries did not load
        if (Build.VERSION.SDK_INT >= 30 && mLayout != null && metaData() != null && metaData().getBoolean(EDITOR_KEY)) {
            getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
            mLayout.setOnApplyWindowInsetsListener((view, insets) -> {
                keyboardInset = insets.getInsets(WindowInsets.Type.ime()).bottom;
                return view.onApplyWindowInsets(insets);
            });
        }
    }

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
        Bundle data = metaData();
        return data != null && data.getString(LIBRARY_KEY) != null ? data.getString(LIBRARY_KEY) : "main";
    }

    private Bundle metaData() {
        try {
            return getPackageManager().getApplicationInfo(getPackageName(), PackageManager.GET_META_DATA).metaData;
        } catch (PackageManager.NameNotFoundException ignored) {
            // The own package is always there; SDL then reports the missing library by name
            return null;
        }
    }
}
