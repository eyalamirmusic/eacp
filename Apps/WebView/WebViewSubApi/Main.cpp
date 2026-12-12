#include "App.h"

#include <Gallery/Demo.h>

EACP_DEMO(WebViewSubApi)
{
    return eacp::Apps::run<MyApp>(argc, argv);
}
