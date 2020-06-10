//
// Created by WolverinDEV on 12/05/2020.
//

#include <files/FileServer.h>
#include <log/LogUtils.h>
#include <files/Config.h>

#include "./client/ConnectedClient.h"
#include "FileServerHandler.h"

using namespace ts::server;
using namespace ts::server::file;

FileServerHandler::FileServerHandler(ts::server::InstanceHandler *instance) : instance_{instance} {}

bool FileServerHandler::initialize(std::string &error) {
    /*
      * FIXME: Ports etc!
      *
         auto bindings_string = this->properties()[property::SERVERINSTANCE_FILETRANSFER_HOST].as<string>();
         auto port = this->properties()[property::SERVERINSTANCE_FILETRANSFER_PORT].as<uint16_t>();
      */
    if(!file::initialize(error))
        return false;

    file::config::ssl_option_supplier = [&]{
        return this->instance_->sslManager()->web_ssl_options();
    };

    auto server = file::server();
    assert(server);

    auto& transfer = server->file_transfer();
    transfer.callback_transfer_registered = std::bind(&FileServerHandler::callback_transfer_registered, this, std::placeholders::_1);
    transfer.callback_transfer_started = std::bind(&FileServerHandler::callback_transfer_started, this, std::placeholders::_1);
    transfer.callback_transfer_finished = std::bind(&FileServerHandler::callback_transfer_finished, this, std::placeholders::_1);

    transfer.callback_transfer_aborted = std::bind(&FileServerHandler::callback_transfer_aborted, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3);
    transfer.callback_transfer_statistics = std::bind(&FileServerHandler::callback_transfer_statistics, this, std::placeholders::_1, std::placeholders::_2);
    return true;
}

void FileServerHandler::finalize() {
    file::finalize();
}

void FileServerHandler::callback_transfer_registered(const std::shared_ptr<transfer::Transfer> &transfer) {
    auto server = this->instance_->getVoiceServerManager()->findServerById(transfer->server->server_id());
    if(!server) return; /* well that's bad */

    const auto bytes = transfer->expected_file_size - transfer->file_offset;
    if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
        server->properties()[property::VIRTUALSERVER_TOTAL_BYTES_UPLOADED] += bytes;
        server->properties()[property::VIRTUALSERVER_MONTH_BYTES_UPLOADED] += bytes;
    } else {
        server->properties()[property::VIRTUALSERVER_TOTAL_BYTES_DOWNLOADED] += bytes;
        server->properties()[property::VIRTUALSERVER_MONTH_BYTES_DOWNLOADED] += bytes;
    }

    auto client = server->find_client_by_id(transfer->client_id);
    if(client && client->getUid() == transfer->client_unique_id) {
        if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
            client->properties()[property::CLIENT_TOTAL_BYTES_UPLOADED] += bytes;
            client->properties()[property::CLIENT_MONTH_BYTES_UPLOADED] += bytes;
        } else {
            client->properties()[property::CLIENT_MONTH_BYTES_DOWNLOADED] += bytes;
            client->properties()[property::CLIENT_MONTH_BYTES_DOWNLOADED] += bytes;
        }
    }
}

void FileServerHandler::callback_transfer_aborted(const std::shared_ptr<transfer::Transfer> &transfer,
                                                  const transfer::TransferStatistics &statistics,
                                                  const ts::server::file::transfer::TransferError &error) {
    auto server = this->instance_->getVoiceServerManager()->findServerById(transfer->server->server_id());
    if(!server) return; /* well that's bad */

    if(statistics.file_total_size < statistics.file_current_offset)
        return;

    const int64_t bytes_left = statistics.file_total_size - statistics.file_current_offset;
    if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
        server->properties()[property::VIRTUALSERVER_TOTAL_BYTES_UPLOADED] += -bytes_left;
        server->properties()[property::VIRTUALSERVER_MONTH_BYTES_UPLOADED] += -bytes_left;
    } else {
        server->properties()[property::VIRTUALSERVER_TOTAL_BYTES_DOWNLOADED] += -bytes_left;
        server->properties()[property::VIRTUALSERVER_MONTH_BYTES_DOWNLOADED] += -bytes_left;
    }

    auto client = server->find_client_by_id(transfer->client_id);
    if(client && client->getUid() == transfer->client_unique_id) {
        if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
            client->properties()[property::CLIENT_TOTAL_BYTES_UPLOADED] += -bytes_left;
            client->properties()[property::CLIENT_MONTH_BYTES_UPLOADED] += -bytes_left;
        } else {
            client->properties()[property::CLIENT_MONTH_BYTES_DOWNLOADED] += -bytes_left;
            client->properties()[property::CLIENT_MONTH_BYTES_DOWNLOADED] += -bytes_left;
        }


        //notifystatusfiletransfer clientftfid=4096 status=2568 failed_permid=234 msg=insufficient\sclient\spermissions\s(failed\son\si_ft_needed_file_upload_power) size=0
        ts::command_builder notify{"notifystatusfiletransfer"};

        notify.put_unchecked(0, "clientftfid", transfer->client_transfer_id);
        notify.put(0, "size", 0); /* not sure where TeamSpeak counts from */

        using ErrorType = ts::server::file::transfer::TransferError::Type;
        switch (error.error_type) {
            case ErrorType::TRANSFER_TIMEOUT:
                notify.put_unchecked(0, "status", (int) error::file_transfer_connection_timeout);
                notify.put_unchecked(0, "msg", findError(error::file_transfer_connection_timeout).message);
                break;

            case ErrorType::DISK_IO_ERROR:
            case ErrorType::DISK_TIMEOUT:
            case ErrorType::DISK_INITIALIZE_ERROR:
                notify.put_unchecked(0, "status", (int) error::file_io_error);
                notify.put_unchecked(0, "msg", findError(error::file_io_error).message);
                break;

            case ErrorType::UNKNOWN:
            case ErrorType::NETWORK_IO_ERROR:
                notify.put_unchecked(0, "status", (int) error::file_connection_lost);
                notify.put_unchecked(0, "msg", findError(error::file_connection_lost).message);
                break;

            case ErrorType::UNEXPECTED_CLIENT_DISCONNECT:
            case ErrorType::UNEXPECTED_DISK_EOF:
                notify.put_unchecked(0, "status", (int) error::file_transfer_interrupted);
                notify.put_unchecked(0, "msg", findError(error::file_transfer_interrupted).message);

            case ErrorType::USER_REQUEST:
                notify.put_unchecked(0, "status", (int) error::file_transfer_canceled);
                notify.put_unchecked(0, "msg", findError(error::file_transfer_canceled).message);
                break;
        }
        notify.put_unchecked(0, "extra_msg", error.error_message);

        client->sendCommand(notify);
    }
}

void FileServerHandler::callback_transfer_statistics(const std::shared_ptr<transfer::Transfer> &transfer,
                                                     const ts::server::file::transfer::TransferStatistics &statistics) {
    auto server = this->instance_->getVoiceServerManager()->findServerById(transfer->server->server_id());
    if(!server) return; /* well that's bad */

    auto client = server->find_client_by_id(transfer->client_id);
    if(!client || client->getUid() != transfer->client_unique_id) {
        /* client not online anymore, but we could still log this as server traffic */
        if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
            server->getServerStatistics()->logFileTransferIn(statistics.delta_file_bytes_transferred);
        } else {
            server->getServerStatistics()->logFileTransferOut(statistics.delta_file_bytes_transferred);
        }
        return;
    }

    if(transfer->direction == transfer::Transfer::DIRECTION_UPLOAD) {
        client->getConnectionStatistics()->logFileTransferIn(statistics.delta_file_bytes_transferred);
    } else {
        client->getConnectionStatistics()->logFileTransferOut(statistics.delta_file_bytes_transferred);
    }

    ts::command_builder notify{"notifyfiletransferprogress"};
    notify.put_unchecked(0, "clientftfid", transfer->client_transfer_id);

    notify.put_unchecked(0, "file_bytes_transferred", statistics.file_bytes_transferred);
    notify.put_unchecked(0, "network_bytes_send", statistics.network_bytes_send);
    notify.put_unchecked(0, "network_bytes_received", statistics.network_bytes_received);

    notify.put_unchecked(0, "file_start_offset", statistics.file_start_offset);
    notify.put_unchecked(0, "file_current_offset", statistics.file_current_offset);
    notify.put_unchecked(0, "file_total_size", statistics.file_total_size);

    notify.put_unchecked(0, "network_current_speed", statistics.current_speed);
    notify.put_unchecked(0, "network_average_speed", statistics.average_speed);

    client->sendCommand(notify);
}

void FileServerHandler::callback_transfer_started(const std::shared_ptr<transfer::Transfer> &transfer) {
    auto server = this->instance_->getVoiceServerManager()->findServerById(transfer->server->server_id());
    if(!server) return; /* well that's bad */

    auto client = server->find_client_by_id(transfer->client_id);
    if(!client || client->getUid() != transfer->client_unique_id) return;


    ts::command_builder notify{"notifyfiletransferstarted"};
    notify.put_unchecked(0, "clientftfid", transfer->client_transfer_id);
    client->sendCommand(notify);
}

void FileServerHandler::callback_transfer_finished(const std::shared_ptr<transfer::Transfer> &transfer) {
    auto server = this->instance_->getVoiceServerManager()->findServerById(transfer->server->server_id());
    if(!server) return; /* well that's bad */

    auto client = server->find_client_by_id(transfer->client_id);
    if(!client || client->getUid() != transfer->client_unique_id) return;

    ts::command_builder notify{"notifystatusfiletransfer"};

    notify.put_unchecked(0, "clientftfid", transfer->client_transfer_id);
    notify.put(0, "size", 0); /* not sure where TeamSpeak counts from */
    notify.put_unchecked(0, "status", (int) error::file_transfer_complete);
    notify.put_unchecked(0, "msg", findError(error::file_transfer_complete).message);

    /* TODO: Some stats? */

    client->sendCommand(notify);
}