#pragma once

#include <mutex>
#include <deque>
#include <string>
#include <memory>
#include <Definitions.h>
#include <sql/SqlQuery.h>
#include "./GroupAssignmentManager.h"
#include "./Group.h"

namespace ts::server {
    namespace vserver {
        class VirtualServerBase;
    }

    namespace groups {
        enum struct GroupCalculateMode {
            LOCAL, /* only calculate clients groups for the local server */
            GLOBAL /* use the parent group manager as well, if existing */
        };

        enum struct ActionReturnCode {
            RENAME_NAME_ALREADY_USED,
            RENAME_GROUP_INVALID_ID,

            DELETE_GROUP_INVALID_ID,

            CUSTOM_ERROR
        };

        class GroupManager {
                friend class Group;
            public:
                GroupManager(vserver::VirtualServerBase* /* virtual server */, std::shared_ptr<GroupManager> /* parent */);
                ~GroupManager();

                bool initialize(std::string& /* error */);
                bool load_data(std::string& /* error */);
                void unload_data();

                [[nodiscard]] inline vserver::VirtualServerBase* virtual_server() { return this->virtual_server_; }

                [[nodiscard]] inline const std::shared_ptr<GroupManager>& parent_manager() { return this->parent_manager_; }
                [[nodiscard]] inline GroupAssignmentManager& assignments() { return this->assignment_manager_; }

                [[nodiscard]] std::deque<std::shared_ptr<ServerGroup>> server_groups(GroupCalculateMode /* mode */);
                [[nodiscard]] std::deque<std::shared_ptr<ChannelGroup>> channel_groups(GroupCalculateMode /* mode */);

                [[nodiscard]] std::shared_ptr<ServerGroup> default_server_group(ClientType /* client type */);
                [[nodiscard]] std::shared_ptr<ChannelGroup> default_channel_group(ClientType /* client type */);

                [[nodiscard]] std::shared_ptr<ServerGroup> find_server_group(GroupId /* group id */);
                [[nodiscard]] std::shared_ptr<ChannelGroup> find_channel_group(GroupId /* group id */);

                [[nodiscard]] std::shared_ptr<ServerGroup> create_server_group(GroupType type, const std::string& /* group name */);
                [[nodiscard]] std::shared_ptr<ServerGroup> create_channel_group(GroupType type, const std::string& /* group name */);

                [[nodiscard]] ActionReturnCode copy_server_group(GroupId /* group id */, GroupType /* target group type */, const std::string& /* target group name */);
                [[nodiscard]] ActionReturnCode copy_channel_group(GroupId /* group id */, GroupType /* target group type */, const std::string& /* target group name */);

                [[nodiscard]] ActionReturnCode copy_server_group_permissions(GroupId /* group id */, GroupId /* target group */);
                [[nodiscard]] ActionReturnCode copy_channel_group_permissions(GroupId /* group id */, GroupId /* target group */);

                [[nodiscard]] ActionReturnCode rename_server_group(GroupId /* group id */, const std::string& /* target group name */);
                [[nodiscard]] ActionReturnCode rename_channel_group(GroupId /* group id */, const std::string& /* target group name */);

                [[nodiscard]] ActionReturnCode delete_server_group(GroupId /* group id */);
                [[nodiscard]] ActionReturnCode delete_channel_group(GroupId /* group id */);
            private:
                vserver::VirtualServerBase* virtual_server_;

                std::shared_ptr<GroupManager> parent_manager_;
                GroupAssignmentManager assignment_manager_;

                std::mutex group_lock_{};

                [[nodiscard]] sql::SqlManager* sql_manager();
                void update_group_name(Group* /* group */);
        };
    }
}