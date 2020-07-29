#pragma once

#include <misc/spin_mutex.h>
#include <mutex>
#include <deque>
#include <protocol/Packet.h>
#include <protocol/generation.h>
#include <protocol/ringbuffer.h>

namespace ts::connection {
    class CryptHandler;
    class CompressionHandler;
    class AcknowledgeManager;
}

namespace ts::stats {
    class ConnectionStatistics;
}

namespace ts::server::server::udp {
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

    struct ReassembledCommand {
        public:
            static ReassembledCommand* allocate(size_t /* command length */);
            static void free(ReassembledCommand* /* command */);

            [[nodiscard]] inline size_t length() const { return this->length_; }
            inline void set_length(size_t length) { assert(this->capacity_ >= length); this->length_ = length; }

            [[nodiscard]] inline size_t capacity() const { return this->capacity_; }

            [[nodiscard]] inline const char* command() const { return (const char*) this + sizeof(ReassembledCommand); }
            [[nodiscard]] inline char* command() { return (char*) this + sizeof(ReassembledCommand); }

            [[nodiscard]] inline std::string_view command_view() const { return std::string_view{this->command(), this->length()}; }

            mutable ReassembledCommand* next_command; /* nullptr by default */
        private:
            explicit ReassembledCommand() = default;

            size_t capacity_;
            size_t length_;
    };

    enum struct PacketProcessResult {
        SUCCESS,
        UNKNOWN_ERROR,

        FUZZ_DROPPED,

        DUPLICATED_PACKET, /* error message contains debug properties */
        BUFFER_OVERFLOW, /* error message contains debug properties */
        BUFFER_UNDERFLOW, /* error message contains debug properties */

        COMMAND_BUFFER_OVERFLOW, /* can cause a total connection drop */
        COMMAND_SEQUENCE_LENGTH_TOO_LONG, /* unrecoverable error */
        COMMAND_TOO_LARGE,
        COMMAND_DECOMPRESS_FAILED,

        DECRYPT_KEY_GEN_FAILED,
        DECRYPT_FAILED, /* has custom message */
    };

    enum struct CommandReassembleResult {
        SUCCESS,

        MORE_COMMANDS_PENDING, /* equal with success */
        NO_COMMANDS_PENDING,

        COMMAND_TOO_LARGE, /* this is a fatal error to the connection */
        COMMAND_DECOMPRESS_FAILED,

        SEQUENCE_LENGTH_TOO_LONG /* unrecoverable error */
    };

    class PacketDecoder {
            typedef protocol::FullPacketRingBuffer<CommandFragment, 32, CommandFragment> command_fragment_buffer_t;
            typedef std::array<command_fragment_buffer_t, 2> command_packet_reassembler;
        public:
            /* direct function calls are better optimized out */
            typedef void(*callback_decoded_packet_t)(void* /* cb argument */, const protocol::ClientPacketParser&);
            typedef void(*callback_decoded_command_t)(void* /* cb argument */, ReassembledCommand*& /* command */); /* must move the command, else it gets freed*/
            typedef void(*callback_send_acknowledge_t)(void* /* cb argument */, uint16_t /* packet id */, bool /* is command low */);

            explicit PacketDecoder(connection::CryptHandler* /* crypt handler */);
            ~PacketDecoder();

            void reset();

            bool verify_encryption(const pipes::buffer_view& /* full packet */);

            /* true if commands might be pending */
            PacketProcessResult process_incoming_data(protocol::ClientPacketParser &/* packet */, std::string& /* error detail */);
            void register_initiv_packet();

            void* callback_argument{nullptr};
            callback_decoded_packet_t callback_decoded_packet{[](auto, auto&){}}; /* needs to be valid all the time! */
            callback_decoded_command_t callback_decoded_command{[](auto, auto&){}}; /* needs to be valid all the time! */
            callback_send_acknowledge_t callback_send_acknowledge{[](auto, auto, auto){}}; /* needs to be valid all the time! */
        private:
            connection::CryptHandler* crypt_handler_{nullptr};
            
            spin_mutex incoming_generation_estimator_lock{};
            std::array<protocol::generation_estimator, 9> incoming_generation_estimators{}; /* implementation is thread save */

            std::recursive_mutex packet_buffer_lock;
            command_packet_reassembler _command_fragment_buffers;

            static inline uint8_t command_fragment_buffer_index(uint8_t packet_index) {
                return packet_index & 0x1U; /* use 0 for command and 1 for command low */
            }

            PacketProcessResult decode_incoming_packet(std::string &error /* error */, protocol::ClientPacketParser &packet_parser/* packet */);
            CommandReassembleResult try_reassemble_ordered_packet(command_fragment_buffer_t& /* buffer */, std::unique_lock<std::mutex>& /* buffer lock */, ReassembledCommand*& /* command */);
    };
}
