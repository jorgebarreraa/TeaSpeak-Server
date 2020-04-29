#pragma once

#include <string>
#include <chrono>
#include <Definitions.h>
#include <condition_variable>
#include <variant>
#include <vector>

namespace ts::server::file {
    enum struct ExecuteStatus {
        UNKNOWN,
        WAITING,
        SUCCESS,
        ERROR
    };

    template <typename error_t, typename response_t>
    class ExecuteResponse {
        public:
            ExecuteStatus status{ExecuteStatus::UNKNOWN};

            [[nodiscard]] inline const response_t& response() const { return std::get<response_t>(this->response_); }
            [[nodiscard]] inline const response_t& error() const { return std::get<error_t>(this->response_); }

            inline void wait() const {
                std::unique_lock nlock{this->notify_mutex};
                this->notify_cv.wait(nlock, [&]{ return this->status != ExecuteStatus::WAITING; });
            }

            template<typename _Rep, typename _Period>
            [[nodiscard]] inline bool wait_for(const std::chrono::duration<_Rep, _Period>& time) const {
                std::unique_lock nlock{this->notify_mutex};
                return this->notify_cv.wait_for(nlock, time, [&]{ return this->status != ExecuteStatus::WAITING; });
            }
        private:
            std::variant<error_t, response_t> response_{};

            std::mutex& notify_mutex;
            std::condition_variable& notify_cv;
    };

    namespace filesystem {
        struct DirectoryQueryError {
            enum Type {
                UNKNOWN,
            };
            Type type{};
            std::string extra_message{};
        };

        struct DirectoryEntry {
            enum Type {
                UNKNOWN,
                DIRECTORY,
                FILE
            };

            Type type{Type::UNKNOWN};
            std::string name{};
            std::chrono::system_clock::time_point created_at{};
            std::chrono::system_clock::time_point modified_at{};

            size_t size{0};
        };

        struct DirectoryModifyError {
            enum Type {
                UNKNOWN,
            };
            Type type{};
            std::string extra_message{};
        };

        struct FileModifyError {
            enum Type {
                UNKNOWN,
            };
            Type type{};
            std::string extra_message{};
        };

        class AbstractProvider {
            public:
                typedef ExecuteResponse<DirectoryQueryError, std::vector<DirectoryEntry>> directory_query_response_t;

                /* channels */
                [[nodiscard]] virtual std::shared_ptr<directory_query_response_t> query_channel_directory(ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<DirectoryModifyError, void>> create_channel_directory(ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<DirectoryModifyError, void>> delete_channel_directory(ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);

                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<FileModifyError, void>> delete_channel_file(ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<FileModifyError, void>> rename_channel_file(ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);

                /* icons */
                [[nodiscard]] virtual std::shared_ptr<directory_query_response_t> query_icon_directory(ServerId /* server */);
                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<FileModifyError, void>> delete_icon(ServerId /* server */, const std::string& /* name */);

                /* avatars */
                [[nodiscard]] virtual std::shared_ptr<directory_query_response_t> query_avatar_directory(ServerId /* server */);
                [[nodiscard]] virtual std::shared_ptr<ExecuteResponse<FileModifyError, void>> delete_avatar(ServerId /* server */, const std::string& /* name */);
            private:
        };
    }

    namespace transfer {
        class AbstractProvider {
            public:
                enum TransferDirection {
                    UPLOAD,
                    DOWNLOAD
                };
                void initialize_channel_transfer(TransferDirection /* direction */, ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
                void initialize_icon_transfer(TransferDirection /* direction */, ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
                void initialize_avatar_transfer(TransferDirection /* direction */, ServerId /* server */, ChannelId /* channel */, const std::string& /* path */);
            private:
        };
    }

    class AbstractFileServer {
        public:
        private:
    };
}