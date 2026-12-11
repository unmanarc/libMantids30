#include "connector.h"
#include "socket_stream.h"
#include <Mantids30/Core/Helpers/callbacks.h>
#include <memory>
#ifndef _WIN32
#include <netinet/in.h>
#endif

using namespace Mantids30::Network::Sockets;
using namespace Mantids30;
using namespace std;

void connectionLoopThread(Connector *parent, const shared_ptr<Connector::Config> &config)
{
#ifdef __linux__
    pthread_setname_np(pthread_self(), "Sock:CLoop");
#endif

    bool cont = true;

    parent->m_stopReconnecting = false;

    int retries = 0;

    for (; cont;)
    {
        std::shared_ptr<Socket_Stream> clientSocket;

        if (config->useTLS)
        {
            clientSocket = make_shared<Socket_TLS>();
        }
        else
        {
            clientSocket = make_shared<Socket_TCP>();
        }

        if (retries == config->maxRetries || parent->m_stopReconnecting)
        {
            MANTIDS30_CALLBACK(config->tcpCallbacks.onMaxRetryLimitReached, config->context, config);
            break;
        }

        MANTIDS30_CALLBACK(config->tcpCallbacks.onPreConnectionAttempt, config->context, config);

        if (config->useTLS)
        {
            std::shared_ptr<Socket_TLS> tlsSocket = std::dynamic_pointer_cast<Socket_TLS>(clientSocket);
            if (tlsSocket)
            {
                // CA Cert Path Defined.
                if (!config->tlsCACertificatePath.empty())
                {
                    if (!tlsSocket->tlsKeys.loadCAFromPEMFile(config->tlsCACertificatePath))
                    {
                        // Error loading Mandatory CA PEM file...
                        MANTIDS30_CALLBACK(config->tlsCallbacks.onInvalidCACertificate, config->context, tlsSocket, config->tlsCACertificatePath);
                        cont = false;
                    }
                }
                else if (config->tlsUseSystemX509Certificates)
                {
                    tlsSocket->tlsKeys.setUseSystemCertificates(true);
                }
                else if (!config->tlsCustomCACertificateText.empty())
                {
                    if (!tlsSocket->tlsKeys.loadCAFromPEMMemory(config->tlsCustomCACertificateText.c_str()))
                    {
                        MANTIDS30_CALLBACK(config->tlsCallbacks.onInvalidCACertificate, config->context, tlsSocket, config->tlsCACertificatePath);
                        cont = false;
                    }
                }
                if (!config->tlsPrivateKeyPath.empty() && !config->tlsCertificatePath.empty())
                {
                    if (!tlsSocket->tlsKeys.loadPrivateKeyFromPEMFile(config->tlsPrivateKeyPath.c_str()))
                    {
                        MANTIDS30_CALLBACK(config->tlsCallbacks.onInvalidPrivateKey, config->context, tlsSocket, config->tlsPrivateKeyPath);
                        cont = false;
                    }
                    if (!tlsSocket->tlsKeys.loadPublicKeyFromPEMFile(config->tlsCertificatePath.c_str()))
                    {
                        MANTIDS30_CALLBACK(config->tlsCallbacks.onInvalidClientCertificate, config->context, tlsSocket, config->tlsCertificatePath);
                        cont = false;
                    }
                }
            }
        }

        if (cont)
        {
            // Use connection loop...
            if (!clientSocket->connectTo(config->host.c_str(), config->port))
            {
                retries++;
                // Error connecting...
                if (!MANTIDS30_CALLBACK_B(config->tcpCallbacks.onConnectionFailure, true, config->context, clientSocket, config))
                {
                    cont = false;
                }
            }
            else
            {
                //retries=0;

                // Connected OK...
                MANTIDS30_CALLBACK(config->tcpCallbacks.onConnectionEstablished, config->context, clientSocket);

                /*                char remotePair[INET6_ADDRSTRLEN+2];
                clientSocket->getRemotePair(remotePair);*/

                int i = parent->handleServerConnection(clientSocket);

                MANTIDS30_CALLBACK(config->tcpCallbacks.onConnectionTerminated, config->context, clientSocket, config, i);
                cont = false;

                /**
                 *  HINT:
                 *
                 *  If you want to persist the connection after this, call another startConnectionLoopThread during the onConnectionTerminated call...
                 */
            }
        }
    }
}

std::thread Mantids30::Network::Sockets::Connector::startConnectionLoopThread(const Connector::Config &parameters)
{
    thread t = thread(connectionLoopThread, this, make_shared<Connector::Config>(parameters));
    return t;
}
