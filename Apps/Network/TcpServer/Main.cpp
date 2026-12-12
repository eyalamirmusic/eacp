// Simplest possible TCP server: listen on a port and echo every line back.
// The mirror image of TcpClient - together they exercise both halves of the
// library with no external server. Ctrl-C to stop.

#include <Gallery/Demo.h>
#include <eacp/Network/Network.h>

EACP_DEMO(TcpServer)
{
    try
    {
        // Zero timeouts == block forever: wait for a client, and wait on its
        // input. That is what a long-lived server wants.
        auto listener = eacp::TCP::Listener::bind(5050, {{0}, {0}});
        eacp::Console::print(eacp::Strings::format(
            "listening on port {} (ctrl-c to stop)", listener.port()));

        while (true)
        {
            auto client = listener.accept();
            eacp::Console::print(eacp::Strings::format("client connected from {}",
                                                       client.address().host));

            try
            {
                while (true)
                    client.send(client.receiveLine() + "\n");
            }
            catch (const eacp::TCP::Error&)
            {
                eacp::Console::print("client disconnected");
            }
        }
    }
    catch (const std::exception& e)
    {
        eacp::Console::printError(eacp::Strings::format("TcpServer: {}", e.what()));
        return 1;
    }
}
