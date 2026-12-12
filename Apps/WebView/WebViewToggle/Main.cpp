#include "App.h"

#include <Gallery/Demo.h>

EACP_DEMO(WebViewToggle)
{
    return eacp::Apps::run<MyApp>(argc, argv);
}
