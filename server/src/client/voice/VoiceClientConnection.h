#pragma once

#include <protocol/ringbuffer.h>
#include <protocol/CompressionHandler.h>
#include <protocol/CryptHandler.h>
#include <ThreadPool/Thread.h>
#include <ThreadPool/Mutex.h>
#include <protocol/buffers.h>
#include <chrono>
#include <deque>
#include <event.h>
#include <condition_variable>
#include <utility>
#include <pipes/buffer.h>
#include "VoiceClient.h"
#include "protocol/AcknowledgeManager.h"
#include <protocol/generation.h>
#include "./PacketEncoder.h"
#include "./PacketDecoder.h"

//#define LOG_ACK_SYSTEM
#ifdef LOG_ACK_SYSTEM
    #define LOG_AUTO_ACK_REQUEST
    #define LOG_AUTO_ACK_RESPONSE
    #define LOG_PKT_RESEND
#endif

//#define PKT_LOG_PING
namespace ts {
    namespace server {
        class VoiceClient;
        class VoiceServer;
    }

    namespace connection {
        struct CommandFragment {
            uint16_t packet_id{0};
            uint16_t packet_generation{0};

            uint8_t packet_flags{0};
            uint32_t payload_length : 24;
            pipes::buffer payload{};

            CommandFragment() { this->payload_length = 0; }
            CommandFragment(uint16_t packetId, uint16_t packetGeneration, uint8_t packetFlags, uint32_t payloadLength, pipes::buffer payload)
                    : packet_id{packetId}, packet_generation{packetGeneration}, packet_flags{packetFlags}, payload_length{payloadLength}, payload{std::move(payload)} {}

            CommandFragment& operator=(const CommandFragment&) = default;
            CommandFragment(const CommandFragment& other) = default;
            CommandFragment(CommandFragment&&) = default;
        };
        static_assert(sizeof(CommandFragment) == 8 + sizeof(pipes::buffer));

        enum struct WriteBufferStatus {
            EMPTY,
            BUFFERS_LEFT,

            NO_CHANGES,

            UNSET
        };

        class VoiceClientConnection {
                friend class server::VoiceServer;
                friend class server::VoiceClient;
            public:
                typedef protocol::PacketRingBuffer<CommandFragment, 32, CommandFragment> command_fragment_buffer_t;
                typedef std::array<command_fragment_buffer_t, 2> command_packet_reassembler;

                explicit VoiceClientConnection(server::VoiceClient*);
                virtual ~VoiceClientConnection();

                [[nodiscard]] inline CryptHandler* getCryptHandler(){ return &crypt_handler; }
                //[[nodiscard]] inline server::VoiceClient* getClient(){ return client; }

                void send_packet(const std::shared_ptr<protocol::ServerPacket>& original_packet, bool copy = false, bool prepare_directly = false);

                /*
                 * Split packets waiting in write_process_queue and moves the final buffers to writeQueue.
                 * @returns true when there are more packets to prepare
                 */
                bool encode_packets();

                /* return 2 => Nothing | 1 => More and buffer is set | 0 => Buffer is set, nothing more */
                [[nodiscard]] WriteBufferStatus pop_write_buffer(pipes::buffer& /* buffer */);

                bool wait_empty_write_and_prepare_queue(std::chrono::time_point<std::chrono::system_clock> until = std::chrono::time_point<std::chrono::system_clock>());

                void reset();

                void force_insert_command(const pipes::buffer_view& /* payload */);
                void register_initiv_packet();
            protected:
                void handle_incoming_datagram(const pipes::buffer_view &buffer);
                bool verify_encryption(const pipes::buffer_view& /* full packet */);

                void register_client_for_write();
            private:
                VirtualServerId server_id{0};
                std::shared_mutex client_mutex{};
                server::VoiceClient* client_handle{nullptr};

                CryptHandler crypt_handler{};
                CompressionHandler compress_handler{};
                AcknowledgeManager acknowledge_handler{};

                //Handle stuff
                void execute_handle_command_packets(const std::chrono::system_clock::time_point& /* scheduled */);
                bool next_reassembled_command(std::unique_lock<std::recursive_timed_mutex> &buffer_execute_lock /* packet channel execute lock */, pipes::buffer & /* buffer*/, uint16_t& /* packet id */);


                /* ---------- Write declarations ---------- */
                spin_lock write_queue_lock; /* queue access isn't for long in general */
                std::deque<pipes::buffer> write_queue;

                server::server::udp::PacketEncoder packet_encoder_;
                server::server::udp::PacketDecoder packet_decoder_;
                /* will be called on the IO thread or if sync has been set directly in any thread */
                void handle_encode_error(const std::shared_ptr<protocol::ServerPacket> &/* the packet */, ts::server::server::udp::PacketEncodeResult& /* error */, std::string& /* custom message */);
                void handle_encoded_buffers(const std::vector<pipes::buffer>& /* buffers */);

                /* will be called on the IO thread */
                void handle_decoded_packet(const protocol::ClientPacketParser&);
                void handle_decode_error();

                static inline uint8_t command_fragment_buffer_index(uint8_t packet_index) {
                    return packet_index & 0x1U; /* use 0 for command and 1 for command low */
                }

                [[nodiscard]] std::string client_log_prefix();
        };
    }
}