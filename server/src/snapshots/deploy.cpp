//
// Created by WolverinDEV on 11/04/2020.
//
#include "./snapshot.h"
#include "./server.h"
#include "./channel.h"
#include "./permission.h"
#include "./client.h"
#include "./groups.h"
#include "../VirtualServerManager.h"
#include <log/LogUtils.h>

using namespace ts;
using namespace ts::server;
using SnapshotType = ts::server::snapshots::type;
using SnapshotVersion = ts::server::snapshots::version_t;

bool VirtualServerManager::deploy_snapshot(std::string &error, ServerId server_id, const command_parser &data) {
    if(data.bulk(0).has_key("version")) {
        return this->deploy_ts3_snapshot(error, server_id, data);
    } else if(data.bulk(1).has_key("snapshot_version")) {
        /* teaspeak snapshot */
        return this->deploy_teaspeak_snapshot(error, server_id, data);
    } else {
        /* old TS3 snapshot format */
        return this->deploy_ts3_snapshot(error, server_id, data);
    }
}

bool VirtualServerManager::deploy_teaspeak_snapshot(std::string &error, ts::ServerId server_id, const ts::command_parser &data) {
    if(!data.bulk(1).has_key("snapshot_version")) {
        error = "Missing snapshot version";
        return false;
    }
    auto version = data.bulk(1).value_as<snapshots::version_t>("snapshot_version");
    auto hash = data.bulk(0).value("hash");

    if(version < 1) {
        error = "snapshot version too old";
        return false;
    } else if(version > 2) {
        error = "snapshot version is too new";
        return false;
    }

    /* the actual snapshot begins at index 2 */
    return this->deploy_raw_snapshot(error, server_id, data, hash, 2, SnapshotType::TEASPEAK, version);
}

bool VirtualServerManager::deploy_ts3_snapshot(std::string &error, ts::ServerId server_id, const ts::command_parser &data) {
    snapshots::version_t version{0};
    if(data.bulk(0).has_key("version"))
        version = data.bulk(0).value_as<snapshots::version_t>("version");

    auto hash = data.bulk(0).value("hash");
    if(data.bulk(0).has_key("salt")) {
        error = "TeaSpeak dosn't support encrypted snapshots yet";
        return false;
    }

    if(version == 0) {
        return this->deploy_raw_snapshot(error, server_id, data, hash, 1, SnapshotType::TEAMSPEAK, version);
    } else if(version == 1) {
        error = "version 1 is an invalid version";
        return false;
    } else if(version == 2) {
        /* compressed data */
        error = "version 2 isn't currently supported";
        return false;
    } else if(version == 3) {
        error = "version 3 isn't currently supported";
        return false;
    } else {
        error = "snapshots with version 1-3 are currently supported";
        return false;
    }
}

struct parse_client_entry {
    snapshots::client_entry parsed_data{};
};

struct parsed_group_entry {
    snapshots::group_entry parsed_data{};
};

bool VirtualServerManager::deploy_raw_snapshot(std::string &error, ts::ServerId server_id, const ts::command_parser &command, const std::string& /* hash */, size_t command_offset,
                                               snapshots::type type, snapshots::version_t version) {
    snapshots::server_entry parsed_server{};
    //TODO: Verify hash

    /* all snapshots start with the virtual server properties */
    {
        snapshots::server_parser parser{type, version, command};
        if(!parser.parse(error, parsed_server, command_offset))
            return false;
    }

    std::vector<snapshots::channel_entry> parsed_channels{};
    /* afterwards all channels */
    {
        snapshots::channel_parser parser{type, version, command};
        auto data = command.bulk(command_offset);
        if(!data.has_key("begin_channels")) {
            error = "missing begin channels token at " + std::to_string(data.command_character_index());
            return false;
        }

        auto end_bulk = command.next_bulk_containing("end_channels", command_offset);
        if(!end_bulk.has_value()) {
            error = "missing end channels token";
            return false;
        } else if(*end_bulk == command_offset) {
            error = "snapshot contains no channels";
            return false;
        }
        parsed_channels.reserve(*end_bulk - command_offset);
        debugMessage(server_id, "Snapshot contains {} channels", *end_bulk - command_offset);

        while(!command.bulk(command_offset).has_key("end_channels")) {
            auto& entry = parsed_channels.emplace_back();
            if(!parser.parse(error, entry, command_offset))
                return false;
        }
        command_offset++; /* the "end_channels" token */
    }

    std::vector<parse_client_entry> parsed_clients{};
    /* after channels all clients */
    {
        snapshots::client_parser parser{type, version, command};
        auto data = command.bulk(command_offset);
        if(!data.has_key("begin_clients")) {
            error = "missing begin clients token at " + std::to_string(data.command_character_index());
            return false;
        }

        auto end_bulk = command.next_bulk_containing("end_clients", command_offset);
        if(!end_bulk.has_value()) {
            error = "missing end clients token";
            return false;
        }
        parsed_channels.reserve(*end_bulk - command_offset);
        debugMessage(server_id, "Snapshot contains {} clients", *end_bulk - command_offset);

        while(!command.bulk(command_offset).has_key("end_clients")) {
            auto& entry = parsed_clients.emplace_back();
            if(!parser.parse(error, entry.parsed_data, command_offset))
                return false;
        }
        command_offset++; /* the "end_clients" token */
    }

    bool server_groups_parsed{false},
            channel_groups_parsed{false},
            client_permissions_parsed{false},
            channel_permissions_parsed{false},
            client_channel_permissions_parsed{false};

    std::vector<parsed_group_entry> parsed_server_groups{};
    snapshots::group_relations parsed_server_group_relations{};

    std::vector<parsed_group_entry> parsed_channel_groups{};
    snapshots::group_relations parsed_channel_group_relations{};

    std::deque<snapshots::permissions_flat_entry> client_permissions{};
    std::deque<snapshots::permissions_flat_entry> channel_permissions{};
    std::deque<snapshots::permissions_flat_entry> client_channel_permissions{};

    /* permissions */
    {
        if(!command.bulk(command_offset++).has_key("begin_permissions")) {
            error = "missing begin permissions key";
            return false;
        }

        snapshots::relation_parser relation_parser{type, version, command};
        while(!command.bulk(command_offset).has_key("end_permissions")) {
            if(command.bulk(command_offset).has_key("server_groups")) {
                if(server_groups_parsed) {
                    error = "duplicated server group list";
                    return false;
                } else server_groups_parsed = true;
                snapshots::group_parser group_parser{type, version, command, "id", permission::teamspeak::GroupType::SERVER};

                /* parse all groups */
                while(!command.bulk(command_offset).has_key("end_groups")){
                    auto& group = parsed_server_groups.emplace_back();
                    if(!group_parser.parse(error, group.parsed_data, command_offset)) /* will consume the end group token */
                        return false;
                    command_offset++; /* for the "end_group" token */
                }
                command_offset++; /* for the "end_groups" token */

                /* parse relations */
                if(!relation_parser.parse(error, parsed_server_group_relations, command_offset))
                    return false;
                command_offset++; /* for the "end_relations" token */

                if(parsed_server_group_relations.size() > 1) {
                    error = "all group relations should be for channel id 0 but received more than one different channel.";
                    return false;
                } else if(!parsed_server_group_relations.empty() && parsed_server_group_relations.begin()->first != 0) {
                    error = "all group relations should be for channel id 0 but received it for " + std::to_string(parsed_server_group_relations.begin()->first);
                    return false;
                }
            } else if(command.bulk(command_offset).has_key("channel_groups")) {
                if(channel_groups_parsed) {
                    error = "duplicated channel group list";
                    return false;
                } else channel_groups_parsed = true;
                snapshots::group_parser group_parser{type, version, command, "id", permission::teamspeak::GroupType::CHANNEL};

                /* parse all groups */
                while(!command.bulk(command_offset).has_key("end_groups")){
                    auto& group = parsed_channel_groups.emplace_back();
                    if(!group_parser.parse(error, group.parsed_data, command_offset))
                        return false;
                    command_offset++; /* for the "end_group" token */
                }
                command_offset++; /* for the "end_groups" token */

                /* parse relations */
                if(!relation_parser.parse(error, parsed_channel_group_relations, command_offset))
                    return false;
                command_offset++; /* for the "end_relations" token */
            } else if(command.bulk(command_offset).has_key("client_flat")) {
                /* client permissions */
                if(client_permissions_parsed) {
                    error = "duplicated client permissions list";
                    return false;
                } else client_permissions_parsed = true;
                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CLIENT};
                if(!flat_parser.parse(error, client_permissions, command_offset))
                    return false;
                command_offset++; /* for the "end_flat" token */
            } else if(command.bulk(command_offset).has_key("channel_flat")) {
                /* channel permissions */
                if(channel_permissions_parsed) {
                    error = "duplicated channel permissions list";
                    return false;
                } else channel_permissions_parsed = true;
                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CHANNEL};
                if(!flat_parser.parse(error, channel_permissions, command_offset))
                    return false;

                command_offset++; /* for the "end_flat" token */
            } else if(command.bulk(command_offset).has_key("channel_client_flat")) {
                /* channel client permissions */
                if(client_channel_permissions_parsed) {
                    error = "duplicated client channel permissions list";
                    return false;
                } else client_channel_permissions_parsed = true;
                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CLIENT};
                if(!flat_parser.parse(error, client_channel_permissions, command_offset))
                    return false;

                command_offset++; /* for the "end_flat" token */
            } else {
                command_offset++;
            }
        }
    }

    /* check if everything has been parsed */
    {
        /* basic stuff */
        if(!server_groups_parsed) {
            error = "missing server groups";
            return false;
        }

        if(!channel_groups_parsed) {
            error = "missing channel groups";
            return false;
        }

        if(!client_permissions_parsed) {
            error = "missing client permissions";
            return false;
        }

        if(!channel_permissions_parsed) {
            error = "missing channel permissions";
            return false;
        }

        if(!client_channel_permissions_parsed) {
            error = "missing client channel permissions";
            return false;
        }
    }

    std::map<ChannelId, ChannelId> channel_id_mapping{};
    std::map<ChannelId, ChannelId> channel_group_id_mapping{};
    std::map<ChannelId, ChannelId> server_group_id_mapping{};

    /* lets start inserting data to the database */
    {
        /* channels */
        {
            /* Assign each channel a new id */
            ChannelId current_id{0};
            for(auto& channel : parsed_channels) {
                const auto new_id = current_id++;
                channel_id_mapping[channel.properties[property::CHANNEL_ID]] = new_id;
                channel.properties[property::CHANNEL_ID] = new_id;
            }

            /* Update channel parents */
            for(auto& channel : parsed_channels) {
                auto pid = channel.properties[property::CHANNEL_PID].as<ChannelId>();
                if(pid > 0) {
                    auto new_id = channel_id_mapping.find(pid);
                    if(new_id == channel_id_mapping.end()) {
                        error = "failed to remap channel parent id for channel \"" + channel.properties[property::CHANNEL_NAME].value() + "\" (snapshot/channel tree broken?)";
                        return false;
                    }
                    channel.properties[property::CHANNEL_PID] = new_id->second;
                }
            }

            //TODO: Insert them into the database
        }

        /* channel permissions */
        {

            for(auto& entry : channel_permissions) {
                auto new_id = channel_id_mapping.find(entry.id1);
                if(new_id == channel_id_mapping.end()) {
                    error = "missing channel id mapping for channel permission entry";
                    return false;
                }
                entry.id1 = new_id->second;
            }
        }

        /* server groups */
        {
            /* TODO: Insert to the database & load result */

        }

        /* channel groups */
        {
            /* TODO: Insert to the database & load the result into the mapping */
        }

        /* client permissions */
        {

        }

        /* register clients in the database */
        {

        }

        /* client channel permissions */
        {
            for(auto& entry : client_channel_permissions) {
                auto new_id = channel_id_mapping.find(entry.id1);
                if(new_id == channel_id_mapping.end()) {
                    error = "missing channel id mapping for client channel permission entry";
                    return false;
                }
                entry.id1 = new_id->second;
            }
        }
    }
    error = "not implemented";
    return false;
}