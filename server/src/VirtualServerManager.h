#pragma once

#include <deque>
#include <EventLoop.h>
#include "src/server/PrecomputedPuzzles.h"
#include "server/VoiceIOManager.h"
#include "VirtualServer.h"
#include <query/command3.h>
#include "snapshots/snapshot.h"

namespace ts::server {
    class InstanceHandler;

    struct ServerReport {
        size_t avariable;
        size_t online;

        size_t slots;
        size_t onlineClients;
        size_t onlineChannels;
    };
    class VirtualServerManager {
        public:
            enum State {
                STOPPED,
                STARTING,
                STARTED,
                STOPPING
            };

            enum struct SnapshotDeployResult {
                SUCCESS,

                REACHED_SOFTWARE_SERVER_LIMIT,
                REACHED_CONFIG_SERVER_LIMIT,
                REACHED_SERVER_ID_LIMIT,

                CUSTOM_ERROR /* error message set */
            };

            explicit VirtualServerManager(InstanceHandler*);
            ~VirtualServerManager();

            bool initialize(bool execute_autostart = true);

            std::shared_ptr<VirtualServer> create_server(std::string hosts, uint16_t port);
            bool deleteServer(std::shared_ptr<VirtualServer>);

            std::shared_ptr<VirtualServer> findServerById(ServerId);
            std::shared_ptr<VirtualServer> findServerByPort(uint16_t);
            uint16_t next_available_port(const std::string& /* host string */);
            ServerId next_available_server_id(bool& /* success */);

            std::deque<std::shared_ptr<VirtualServer>> serverInstances(){
                threads::MutexLock l(this->instanceLock);
                return instances;
            }

            ServerReport report();
            OnlineClientReport clientReport();
            size_t runningServers();
            size_t usedSlots();

            void executeAutostart();
            void shutdownAll(const std::string&);

            //Dotn use shared_ptr references to keep sure that they be hold in memory
            bool createServerSnapshot(Command &cmd, std::shared_ptr<VirtualServer> server, int version, std::string &error);
            std::shared_ptr<VirtualServer> createServerFromSnapshot(std::shared_ptr<VirtualServer> old, std::string, uint16_t, const ts::Command &, std::string &);

            //Dotn use shared_ptr references to keep sure that they be hold in memory
            SnapshotDeployResult deploy_snapshot(std::string& /* error */, std::shared_ptr<VirtualServer> /* target server */, const command_parser& /* source */);

            udp::PuzzleManager* rsaPuzzles() { return this->puzzles; }

            event::EventExecutor* get_join_loop() { return this->join_loop; }
            event::EventExecutor* get_executor_loop() { return this->execute_loop; }

            inline void adjust_executor_threads() {
                std::unique_lock instance_lock(this->instanceLock);
                auto instance_count = this->instances.size();
                instance_lock.unlock();

                auto threads = std::min(config::threads::voice::execute_per_server * instance_count, config::threads::voice::execute_limit);
                this->execute_loop->threads(threads);
            }
            io::VoiceIOManager* ioManager(){ return this->_ioManager; }

            /* This must be recursive */
            threads::Mutex server_create_lock;

            State getState() { return this->state; }
        private:
            State state = State::STOPPED;
            InstanceHandler* handle;
            threads::Mutex instanceLock;
            std::deque<std::shared_ptr<VirtualServer>> instances;
            udp::PuzzleManager* puzzles{nullptr};

            event::EventExecutor* execute_loop = nullptr;
            event::EventExecutor* join_loop = nullptr;
            threads::Scheduler* handshakeTickers = nullptr;
            io::VoiceIOManager* _ioManager = nullptr;

            struct {
                std::thread executor{};
                std::condition_variable condition;
                std::mutex lock;
            } acknowledge;

            void tickHandshakeClients();

            void delete_server_in_db(ServerId /* server id */, bool /* data only */);
            void change_server_id_in_db(ServerId /* old id */, ServerId /* new id */);

            bool try_deploy_snapshot(std::string& /* error */, ServerId /* target server id */, ServerId /* logging server id */, const command_parser& /* source */);
    };
}