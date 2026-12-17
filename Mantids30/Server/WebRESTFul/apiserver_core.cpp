#include "apiserver_core.h"

#include <Mantids30/Network/Sockets/socket_tls.h>
#include <Mantids30/Protocol/HTTP/httpv1_server.h>

#include <memory>
#include <thread>

using namespace Mantids30::Server::WebRESTFul;
using namespace Mantids30;

APIServerCore::APIServerCore()
{
    m_multiThreadedAcceptor = std::make_shared<Mantids30::Network::Sockets::Acceptors::MultiThreaded>();
    m_poolThreadedAcceptor = std::make_shared<Mantids30::Network::Sockets::Acceptors::PoolThreaded>();
}

APIServerCore::~APIServerCore()
{
    stopAcceptors();
}

void APIServerCore::stopAcceptors()
{
    // Acceptor threads retain shared ownership until they are explicitly stopped.
    if (m_multiThreadedAcceptor)
    {
        m_multiThreadedAcceptor->stop();
        m_multiThreadedAcceptor.reset();
    }
    if (m_poolThreadedAcceptor)
    {
        m_poolThreadedAcceptor->stop();
        // The worker owns its pool; wait until queued callbacks have finished.
        while (m_poolThreadedAcceptor->isRunning())
        {
            std::this_thread::yield();
        }
        m_poolThreadedAcceptor.reset();
    }
}

void APIServerCore::setAcceptPoolThreaded(const std::list<std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream>> &listenerSockets, const boost::property_tree::ptree &ptree)
{
    for (const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &socket : listenerSockets)
    {
        m_poolThreadedAcceptor->addAcceptorSocket(socket);
    }
    this->m_listenerSockets = listenerSockets;

    m_poolThreadedAcceptor->callbacks.setAllContexts(this);
    m_poolThreadedAcceptor->callbacks.onClientConnected = handleConnect;
    m_poolThreadedAcceptor->callbacks.onProtocolInitializationFailure = handleInitFailed;
    m_poolThreadedAcceptor->callbacks.onClientAcceptTimeoutOccurred = handleTimeOut;

    m_poolThreadedAcceptor->parameters.setConfig(ptree);

    // Set acceptor type
    m_acceptorType = AcceptorType::POOL_THREADED;
}

void APIServerCore::setAcceptMultiThreaded(const std::list<std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream>> &listenerSockets, const boost::property_tree::ptree &ptree)
{
    for (const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &socket : listenerSockets)
    {
        m_multiThreadedAcceptor->addAcceptorSocket(socket);
    }
    this->m_listenerSockets = listenerSockets;

    m_multiThreadedAcceptor->callbacks.setAllContexts(this);
    m_multiThreadedAcceptor->callbacks.onClientConnected = handleConnect;
    m_multiThreadedAcceptor->callbacks.onProtocolInitializationFailure = handleInitFailed;
    m_multiThreadedAcceptor->callbacks.onClientAcceptTimeoutOccurred = handleTimeOut;
    m_multiThreadedAcceptor->callbacks.onClientConnectionLimitPerIPReached = handleConnectionLimit;

    m_multiThreadedAcceptor->parameters.setConfig(ptree);

    // Set acceptor type
    m_acceptorType = AcceptorType::MULTI_THREADED;
}

void APIServerCore::startInBackground()
{
    checkEngineStatus();

    // Start the appropriate acceptor based on the set mode
    switch (m_acceptorType)
    {
    case AcceptorType::MULTI_THREADED:
        m_multiThreadedAcceptor->startInBackground();
        break;
    case AcceptorType::POOL_THREADED:
        m_poolThreadedAcceptor->startInBackground();
        break;
    case AcceptorType::NONE:
        throw std::runtime_error("Acceptor type not defined in API Web Engine Core.");
        break;
    }

    // Report the final settings for both programmatic and builder-based PWA configuration.
    if (config.appLog)
    {
        if (const auto pwa = config.getPWAConfig())
        {
            config.appLog->log0("PWA", Mantids30::Runtime::Logs::LogLevel::INFO,
                                "Service started with PWA enabled: name='%s', shortName='%s', display='%s', startURL='%s', scope='%s', "
                                "manifest='%s', serviceWorker='%s', registrationScript='%s', icons=%zu",
                                pwa->name.c_str(), (pwa->shortName.empty() ? pwa->name : pwa->shortName).c_str(),
                                pwa->display.c_str(), pwa->startURL.c_str(), pwa->scope.c_str(), pwa->manifestPath.c_str(),
                                pwa->serviceWorkerPath.c_str(), pwa->registrationScriptPath.c_str(), pwa->icons.size());
        }
    }
}

void APIServerCore::setWebsocketEndpoints(const std::shared_ptr<Mantids30::Server::WebRESTFul::WebSocket::Endpoints> &newWebsocketEndpoints)
{
    m_websocketEndpoints = newWebsocketEndpoints;
    if (m_websocketEndpoints)
    {
        m_websocketEndpoints->config = &(this->config.webSockets);
    }
}

std::list<std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream>> APIServerCore::getListenerSockets() const
{
    return m_listenerSockets;
}

void APIServerCore::handleVirtualConnection(const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream_Dummy> &virtualConnection)
{
    handleConnect(this, virtualConnection);
}

void APIServerCore::handleConnect(void *context, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock)
{
    APIServerCore *webserver = static_cast<APIServerCore *>(context);

    std::string tlsCN;
    if (sock->isSecure())
    {
        std::shared_ptr<Mantids30::Network::Sockets::Socket_TLS> tlsSock = std::dynamic_pointer_cast<Mantids30::Network::Sockets::Socket_TLS>(sock);
        if (tlsSock)
        {
            tlsCN = tlsSock->getTLSPeerCN();
        }
    }

    // Use Nagle:
    std::shared_ptr<Mantids30::Network::Sockets::Socket_TCP> tcpSock = std::dynamic_pointer_cast<Mantids30::Network::Sockets::Socket_TCP>(sock);
    if (tcpSock)
    {
        tcpSock->setTcpNoDelayOption(false);
    }

    // Prepare the web services handler.
    std::shared_ptr<APIServer_ClientHandler> apiWebServerClientHandler = webserver->createNewAPIServer_ClientHandler(webserver, sock);
    // Assign endpoints:
    apiWebServerClientHandler->m_websocketEndpoints = webserver->m_websocketEndpoints;
    // Set client information:
    apiWebServerClientHandler->clientRequest.networkClientInfo.setClientInformation(sock->getRemotePairStr(), sock->isSecure(), tlsCN);
    // Set the configuration:
    apiWebServerClientHandler->config = &(webserver->config);

    // Callback on client connected.
    if (webserver->callbacks.onClientConnected.call(webserver, sock))
    {
        // Handle the Web Server.
        Mantids30::Core::Memory::Streams::Parser::ParseResult err;
        apiWebServerClientHandler->parseObject(&err);
    }
}

void APIServerCore::handleInitFailed(void *context, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &s)
{
    APIServerCore *webserver = static_cast<APIServerCore *>(context);
    webserver->callbacks.onProtocolInitializationFailure.call(webserver, s);
}

void APIServerCore::handleTimeOut(void *context, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &s)
{
    APIServerCore *webserver = static_cast<APIServerCore *>(context);
    if (webserver->callbacks.onClientAcceptTimeoutOccurred.call(webserver, s))
    {
        s->writeString("HTTP/1.1 503 Service Temporarily Unavailable\r\n");
        s->writeString("Content-Type: text/html; charset=UTF-8\r\n");
        s->writeString("Connection: close\r\n");
        s->writeString("\r\n");
        s->writeString("<center><h1>503 Service Temporarily Unavailable</h1></center><hr>\r\n");
    }
}

void APIServerCore::handleConnectionLimit(void *context, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &s)
{
    APIServerCore *webserver = static_cast<APIServerCore *>(context);
    if (webserver->callbacks.onClientConnectionLimitPerIPReached.call(webserver, s))
    {
        s->writeString("HTTP/1.1 503 Service Temporarily Unavailable\r\n");
        s->writeString("Content-Type: text/html; charset=UTF-8\r\n");
        s->writeString("Connection: close\r\n");
        s->writeString("\r\n");
        s->writeString("<center><h1>503 Service Temporarily Unavailable</h1></center><hr>\r\n");
    }
}
