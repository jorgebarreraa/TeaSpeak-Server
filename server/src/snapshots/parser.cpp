//
// Created by WolverinDEV on 30/07/2020.
//

#include <Definitions.h>
#include <log/LogUtils.h>

#include "./snapshot.h"
#include "./server.h"
#include "./client.h"
#include "./channel.h"
#include "./music.h"
#include "./groups.h"
#include "./snapshot_data.h"

using namespace ts::server;

bool snapshots::parse_snapshot(snapshot_data &result, std::string &error, ServerId server_id, const command_parser &data) {
    if(data.bulk(0).has_key("version")) {
        return snapshots::parse_snapshot_ts3(result, error, server_id, data);
    } else if(data.bulk(1).has_key("snapshot_version")) {
        /* teaspeak snapshot */
        return snapshots::parse_snapshot_teaspeak(result, error, server_id, data);
    } else {
        /* old TS3 snapshot format */
        return snapshots::parse_snapshot_ts3(result, error, server_id, data);
    }
}

bool snapshots::parse_snapshot_teaspeak(snapshot_data &result, std::string &error, ts::ServerId server_id, const ts::command_parser &data) {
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
    return snapshots::parse_snapshot_raw(result, error, server_id, data, hash, 2, type::TEASPEAK, version);
}

bool snapshots::parse_snapshot_ts3(snapshot_data &result, std::string &error, ts::ServerId server_id, const ts::command_parser &data) {
    snapshots::version_t version{0};
    if(data.bulk(0).has_key("version"))
        version = data.bulk(0).value_as<snapshots::version_t>("version");

    auto hash = data.bulk(0).value("hash");
    if(data.bulk(0).has_key("salt")) {
        error = "TeaSpeak dosn't support encrypted snapshots yet";
        return false;
    }

    if(version == 0) {
        return snapshots::parse_snapshot_raw(result, error, server_id, data, hash, 1, type::TEAMSPEAK, version);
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

bool snapshots::parse_snapshot_raw(snapshot_data &snapshot_data, std::string &error, ServerId server_id, const command_parser &command,
                                    const std::string &hash, size_t command_offset, snapshots::type type, snapshots::version_t version) {
    //TODO: Verify hash

    /* all snapshots start with the virtual server properties */
    {
        snapshots::server_parser parser{type, version, command};
        if(!parser.parse(error, snapshot_data.parsed_server, command_offset))
            return false;
    }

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
        snapshot_data.parsed_channels.reserve(*end_bulk - command_offset);
        debugMessage(server_id, "Snapshot contains {} channels", *end_bulk - command_offset);

        while(!command.bulk(command_offset).has_key("end_channels")) {
            auto& entry = snapshot_data.parsed_channels.emplace_back();
            if(!parser.parse(error, entry, command_offset))
                return false;
        }
        command_offset++; /* the "end_channels" token */
    }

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
        snapshot_data.parsed_channels.reserve(*end_bulk - command_offset);
        debugMessage(server_id, "Snapshot contains {} clients", *end_bulk - command_offset);

        while(!command.bulk(command_offset).has_key("end_clients")) {
            auto& entry = snapshot_data.parsed_clients.emplace_back();
            if(!parser.parse(error, entry, command_offset))
                return false;
        }
        command_offset++; /* the "end_clients" token */
    }

    /* permissions */
    {
        bool server_groups_parsed{false},
                channel_groups_parsed{false},
                client_permissions_parsed{false},
                channel_permissions_parsed{false},
                client_channel_permissions_parsed{false};

        if(!command.bulk(command_offset++).has_key("begin_permissions")) {
            error = "missing begin permissions key";
            return false;
        }

        snapshots::relation_parser relation_parser{type, version, command};
        while(!command.bulk(command_offset).has_key("end_permissions")) {
            if(command.bulk(command_offset).has_key("server_groups")) {
                if(std::exchange(server_groups_parsed, true)) {
                    error = "duplicated server group list";
                    return false;
                }

                snapshots::group_parser group_parser{type, version, command, "id", permission::teamspeak::GroupType::SERVER};

                /* parse all groups */
                while(!command.bulk(command_offset).has_key("end_groups")){
                    auto& group = snapshot_data.parsed_server_groups.emplace_back();
                    if(!group_parser.parse(error, group, command_offset)) /* will consume the end group token */
                        return false;
                    command_offset++; /* for the "end_group" token */
                }
                command_offset++; /* for the "end_groups" token */

                /* parse relations */
                if(!relation_parser.parse(error, snapshot_data.parsed_server_group_relations, command_offset))
                    return false;
                command_offset++; /* for the "end_relations" token */

                if(snapshot_data.parsed_server_group_relations.size() > 1) {
                    error = "all group relations should be for channel id 0 but received more than one different channel.";
                    return false;
                } else if(!snapshot_data.parsed_server_group_relations.empty() && snapshot_data.parsed_server_group_relations.begin()->first != 0) {
                    error = "all group relations should be for channel id 0 but received it for " + std::to_string(snapshot_data.parsed_server_group_relations.begin()->first);
                    return false;
                }
            } else if(command.bulk(command_offset).has_key("channel_groups")) {
                if(std::exchange(channel_groups_parsed, true)) {
                    error = "duplicated channel group list";
                    return false;
                }

                snapshots::group_parser group_parser{type, version, command, "id", permission::teamspeak::GroupType::CHANNEL};

                /* parse all groups */
                while(!command.bulk(command_offset).has_key("end_groups")){
                    auto& group = snapshot_data.parsed_channel_groups.emplace_back();
                    if(!group_parser.parse(error, group, command_offset))
                        return false;
                    command_offset++; /* for the "end_group" token */
                }
                command_offset++; /* for the "end_groups" token */

                /* parse relations */
                if(!relation_parser.parse(error, snapshot_data.parsed_channel_group_relations, command_offset))
                    return false;
                command_offset++; /* for the "end_relations" token */
            } else if(command.bulk(command_offset).has_key("client_flat")) {
                /* client permissions */
                if(std::exchange(client_permissions_parsed, true)) {
                    error = "duplicated client permissions list";
                    return false;
                }

                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CLIENT};
                if(!flat_parser.parse(error, snapshot_data.client_permissions, command_offset))
                    return false;
                command_offset++; /* for the "end_flat" token */
            } else if(command.bulk(command_offset).has_key("channel_flat")) {
                /* channel permissions */
                if(std::exchange(channel_permissions_parsed, true)) {
                    error = "duplicated channel permissions list";
                    return false;
                }

                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CHANNEL};
                if(!flat_parser.parse(error, snapshot_data.channel_permissions, command_offset))
                    return false;

                command_offset++; /* for the "end_flat" token */
            } else if(command.bulk(command_offset).has_key("channel_client_flat")) {
                /* channel client permissions */
                if(std::exchange(client_channel_permissions_parsed, true)) {
                    error = "duplicated client channel permissions list";
                    return false;
                }

                snapshots::flat_parser flat_parser{type, version, command, permission::teamspeak::GroupType::CLIENT};
                if(!flat_parser.parse(error, snapshot_data.client_channel_permissions, command_offset))
                    return false;

                command_offset++; /* for the "end_flat" token */
            } else {
                command_offset++;
            }
        }

        /* check if everything has been parsed */
        {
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
    }

    if(type == snapshots::type::TEASPEAK && version >= 2) {

        bool music_bots_parsed{false},
                playlist_parsed{false},
                playlist_songs_parsed{false};

        if(!command.bulk(command_offset++).has_key("begin_music")) {
            error = "missing begin music key";
            return false;
        }

        while(!command.bulk(command_offset).has_key("end_music")) {
            if(command.bulk(command_offset).has_key("begin_bots")) {
                if(std::exchange(music_bots_parsed, true)) {
                    error = "duplicated music bot list";
                    return false;
                }

                snapshots::music_bot_parser parser{type, version, command};
                while(!command.bulk(command_offset).has_key("end_bots")) {
                    auto& bot = snapshot_data.music_bots.emplace_back();

                    if(!parser.parse(error, bot, command_offset))
                        return false;
                }
            } else if(command.bulk(command_offset).has_key("begin_playlist")) {
                if(std::exchange(playlist_parsed, true)) {
                    error = "duplicated playlist list";
                    return false;
                }

                snapshots::playlist_parser parser{type, version, command};
                while(!command.bulk(command_offset).has_key("end_playlist")) {
                    auto& playlist = snapshot_data.playlists.emplace_back();

                    if(!parser.parse(error, playlist, command_offset))
                        return false;
                }
            } else if(command.bulk(command_offset).has_key("begin_playlist_songs")) {
                if(std::exchange(playlist_songs_parsed, true)) {
                    error = "duplicated playlist songs list";
                    return false;
                }

                snapshots::playlist_song_parser parser{type, version, command};

                PlaylistId current_playlist_id{0};
                while(!command.bulk(command_offset).has_key("end_playlist_songs")) {
                    if(snapshot_data.playlist_songs.empty() || command.bulk(command_offset).has_key("song_playlist_id"))
                        current_playlist_id = command.bulk(command_offset).value_as<PlaylistId>("song_playlist_id");

                    auto& playlist_song = snapshot_data.playlist_songs.emplace_back();
                    playlist_song.playlist_id = current_playlist_id;

                    if(!parser.parse(error, playlist_song, command_offset))
                        return false;
                }
            }
        }

        /* check if everything has been parsed */
        if(!music_bots_parsed) {
            error = "missing music bots";
            return false;
        }

        if(!playlist_parsed) {
            error = "missing playlists";
            return false;
        }

        if(!playlist_songs_parsed) {
            error = "missing playlist songs";
            return false;
        }
    }

    return true;
}