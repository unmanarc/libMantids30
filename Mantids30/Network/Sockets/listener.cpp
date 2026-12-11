#include "listener.h"
#include "socket_stream.h"
#include <Mantids30/Core/Helpers/callbacks.h>

#include "acceptor_multithreaded.h"
#include <memory>

using namespace Mantids30::Network::Sockets;
using namespace Mantids30;
using namespace std;

void Listener::incomingConnection(void *context, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &socketStream)
{
    Listener *threadParams = static_cast<Listener *>(context);
    MANTIDS30_CALLBACK(threadParams->tcpCallbacks.onClientConnected, threadParams->listenerContext, socketStream);
    int connectionStatus = threadParams->handleClientConnection(socketStream);
    MANTIDS30_CALLBACK(threadParams->tcpCallbacks.onClientDisconnected, threadParams->listenerContext, socketStream, connectionStatus);
}

bool Listener::startListeningInBackground(const Config &parameters)
{
    // TODO: this is repeated code... we should pass this to socket_tls? and personalize the socket options...
    std::shared_ptr<Mantids30::Network::Sockets::Acceptors::MultiThreaded> multiThreadedAcceptor = std::make_shared<Mantids30::Network::Sockets::Acceptors::MultiThreaded>();

    std::shared_ptr<Socket_Stream> listenerSocket = parameters.useTLS ? std::make_shared<Socket_TLS>() : std::make_shared<Socket_TCP>();

    bool cont = true;

    if (parameters.useTLS)
    {
        std::shared_ptr<Socket_TLS> tlsSocket = std::dynamic_pointer_cast<Socket_TLS>(listenerSocket);
        if (tlsSocket)
        {
            if (!parameters.tlsCACertificatePath.empty() && !tlsSocket->tlsKeys.loadCAFromPEMFile(parameters.tlsCACertificatePath))
            {
                // Error loading Optional CA PEM file...
                MANTIDS30_CALLBACK(tlsCallbacks.onInvalidCACertificate, listenerContext, tlsSocket, parameters.tlsCACertificatePath);
                cont = false;
            }
            if (!parameters.tlsPrivateKeyPath.empty() && !parameters.tlsCertificatePath.empty())
            {
                if (!tlsSocket->tlsKeys.loadPrivateKeyFromPEMFile(parameters.tlsPrivateKeyPath.c_str()))
                {
                    MANTIDS30_CALLBACK(tlsCallbacks.onInvalidPrivateKey, listenerContext, tlsSocket, parameters.tlsPrivateKeyPath);
                    cont = false;
                }
                if (!tlsSocket->tlsKeys.loadPublicKeyFromPEMFile(parameters.tlsCertificatePath.c_str()))
                {
                    MANTIDS30_CALLBACK(tlsCallbacks.onInvalidClientCertificate, listenerContext, tlsSocket, parameters.tlsCertificatePath);
                    cont = false;
                }
            }
        }
    }

    listenerSocket->setUseIPv6(parameters.useIPv6);

    if (!cont || !listenerSocket->listenOn(parameters.listenPort, parameters.listenAddr.c_str()))
    {
        MANTIDS30_CALLBACK(tcpCallbacks.onListeningFailed, listenerContext, listenerSocket);
        return false;
    }

    MANTIDS30_CALLBACK(tcpCallbacks.onListeningSuccess, listenerContext, listenerSocket);

    // STREAM MANAGER:
    multiThreadedAcceptor->addAcceptorSocket(listenerSocket);
    multiThreadedAcceptor->parameters.setMaxConcurrentClients(parameters.maxConcurrentClients);
    multiThreadedAcceptor->parameters.setMaxConnectionsPerIP(parameters.maxConnectionsPerIP);

    // Set callbacks:
    multiThreadedAcceptor->callbacks.contextOnConnect = this;
    multiThreadedAcceptor->callbacks.contextOnInitFail = listenerContext;
    multiThreadedAcceptor->callbacks.contextonClientConnectionLimitPerIPReached = listenerContext;
    multiThreadedAcceptor->callbacks.contextOnTimedOut = listenerContext;

    multiThreadedAcceptor->callbacks.onClientConnected = &incomingConnection;
    multiThreadedAcceptor->callbacks.onClientAcceptTimeoutOccurred = tcpCallbacks.onClientAcceptTimeoutOccurred;
    multiThreadedAcceptor->callbacks.onClientConnectionLimitPerIPReached = tcpCallbacks.onClientConnectionLimitPerIPReached;
    multiThreadedAcceptor->callbacks.onProtocolInitializationFailure = tlsCallbacks.onProtocolInitializationFailure;

    multiThreadedAcceptor->startInBackground();

    return true;
}
