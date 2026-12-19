#include <android_native_app_glue.h>

#include <stdlib.h>

int main(int argc, char* argv[]);

void eacpAndroidStart(struct android_app* app);
int eacpAndroidFinish(struct android_app* app);

// Runs once per activity, so a recreated activity runs main() again in the
// same process (Docs/Android.md, "The activity lifecycle").
void android_main(struct android_app* app)
{
    char name[] = "eacp";
    char* argv[] = {name, NULL};

    eacpAndroidStart(app);
    int result = main(1, argv);

    if (eacpAndroidFinish(app))
        return;

    exit(result);
}
