#include "App.h"

#include <Gallery/Demo.h>

EACP_DEMO(WebViewTodo)
{
    return eacp::Apps::run<MyApp>(argc, argv);
}
