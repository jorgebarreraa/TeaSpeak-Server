//
// Created by WolverinDEV on 03/03/2020.
//

#include "Group.h"
#include "./GroupManager.h"

using namespace ts::server::groups;

Group::Group(const std::shared_ptr<GroupManager> &manager, ts::GroupId id, ts::server::groups::GroupType type, std::string name,
             std::shared_ptr<permission::v2::PermissionRegister> permissions) : manager_{manager}, group_id_{id}, type_{type}, name_{std::move(name)}, permissions_{std::move(permissions)} { }

void Group::set_display_name(const std::string &name) {
    this->name_ = name;

    auto handle = this->manager_.lock();
    if(handle) handle->update_group_name(this);
}

void Group::set_permissions(const std::shared_ptr<permission::v2::PermissionRegister> &permissions) {
    assert(permissions);
    this->permissions_ = permissions;
}