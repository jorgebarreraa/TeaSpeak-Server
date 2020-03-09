#pragma once

#include <netinet/in.h>
#include <deque>
#include <ThreadPool/Thread.h>
#include <ThreadPool/Mutex.h>
#include <event.h>
#include <condition_variable>
#include <misc/net.h>
#include <protocol/ringbuffer.h>
#include "VoiceIOManager.h"

namespace ts {
    namespace server {
        namespace server::udp {
            class POWHandler;
        }

        class VirtualServer;
        class ConnectedClient;
        class VoiceClient;
        class POWHandler;

        struct VoiceServerBinding {
            sockaddr_storage address{};
            int file_descriptor = 0;

            inline std::string address_string() { return net::to_string(address); }
            inline uint16_t address_port() { return net::port(address); }
        };

        class VoiceServer {
                friend class VoiceClient;
                friend class io::VoiceIOManager;
                friend struct io::IOEventLoopEvents;
                friend class server::udp::POWHandler;
            public:
                explicit VoiceServer(const std::shared_ptr<VirtualServer>& server);
                ~VoiceServer();

                bool start(const std::deque<std::shared_ptr<VoiceServerBinding>>&, std::string&);
                bool stop(const std::chrono::milliseconds& flushTimeout = std::chrono::milliseconds(1000));

                std::shared_ptr<VoiceClient> findClient(ClientId);
                std::shared_ptr<VoiceClient> findClient(sockaddr_in* addr, bool lock = true);
                std::shared_ptr<VoiceClient> findClient(sockaddr_in6* addr, bool lock = true);
                inline std::shared_ptr<VoiceClient> findClient(sockaddr_storage* address, bool lock = true) {
                    return address->ss_family == AF_INET ?
                                this->findClient((sockaddr_in*) address, lock) :
                           address->ss_family == AF_INET6 ?
                               this->findClient((sockaddr_in6*) address, lock) :
                           nullptr;
                }

                bool unregisterConnection(std::shared_ptr<VoiceClient>);
                inline std::deque<std::shared_ptr<VoiceServerBinding>> activeBindings() {
                    std::deque<std::shared_ptr<VoiceServerBinding>> result;
                    for(const auto& entry : this->bindings)
                        if(entry->file_descriptor > 0) result.push_back(entry);
                    return result;
                }

                inline std::shared_ptr<VirtualServer> get_server() { return this->server; }
            private:
                std::unique_ptr<POWHandler> pow_handler;
                std::shared_ptr<VirtualServer> server = nullptr;

                bool running = false;
                std::deque<std::shared_ptr<VoiceServerBinding>> bindings;

                std::recursive_mutex connectionLock;
                std::deque<std::shared_ptr<VoiceClient>> activeConnections;
            public: //lib event
                void triggerWrite(const std::shared_ptr<VoiceClient> &);
                void schedule_command_handling(VoiceClient const *client);

                void tickHandshakingClients();
                void execute_resend(const std::chrono::system_clock::time_point& /* now */, std::chrono::system_clock::time_point& /* next resend */);
                void send_datagram(int /* socket */, io::datagram_packet_t /* packet */);

                std::shared_ptr<io::IOServerHandler> io;
            private:
                static void handleMessageRead(int, short, void *);
                static void handleMessageWrite(int, short, void *);

                /* execute loop */
                /* TODO
                std::mutex execute_list_lock;
                protocol::RingBuffer<ClientId, 128, uint8_t> execute_list;
                void run_execute_clients();
                 */
        };
    }
}