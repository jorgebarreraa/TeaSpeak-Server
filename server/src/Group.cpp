#include <algorithm>
#include <utility>
#include <log/LogUtils.h>
#include <misc/memtracker.h>
#include "Group.h"
#include "TSServer.h"
#include "src/client/ConnectedClient.h"
#include "InstanceHandler.h"
#include "src/server/file/FileServer.h"

using namespace std;
using namespace std::chrono;
using namespace ts;
using namespace ts::server;
using namespace ts::permission;

extern InstanceHandler* serverInstance;
Group::Group(GroupManager* handle, GroupTarget target, GroupType type, GroupId groupId) : _target(target), _type(type) {
    memtrack::allocated<Group>(this);
    this->handle = handle;

    this->_properties = new Properties();
	this->_properties->register_property_type<property::GroupProperties>();
	this->setPermissionManager(make_shared<permission::v2::PermissionManager>());

	this->properties()[property::GROUP_ID] = groupId;
	this->properties()[property::GROUP_TYPE] = type;
	/*
    this->_properties->registerProperty("sgid", groupId, PROP_GROUP_INIT_SERVER);
    this->_properties->registerProperty("cgid", groupId, PROP_GROUP_INIT_CHANNEL);
    this->_properties->registerProperty("gid", groupId, PROP_PRIVATE_TEMP);


    this->_properties->registerProperty("type", (uint8_t) type, PROP_GROUP_INIT);
    this->_properties->registerProperty("name", "Undefined group #" + to_string(groupId), PROP_GROUP_INIT | PROP_SNAPSHOT);
    this->_properties->registerProperty("sortid", 0, PROP_GROUP_INIT);
    this->_properties->registerProperty("savedb", 0, PROP_GROUP_INIT);
    this->_properties->registerProperty("namemode", 0, PROP_GROUP_INIT);
    this->_properties->registerProperty("iconid", 0, PROP_GROUP_INIT);

    this->_properties->registerProperty("default_group", false, PROP_PRIVATE_TEMP);
    */

    this->_properties->registerNotifyHandler([&](Property& prop){
        if((prop.type().flags & property::FLAG_SAVE) == 0) return;
        if(!this->handle) return;

        std::string sql;
        if(prop.hasDbReference()){
            sql = "UPDATE `properties` SET `value` = :value WHERE `serverId` = :sid AND `type` = :type AND `id` = :gid AND `key` = :key";
        } else {
            prop.setDbReference(true);
            sql = "INSERT INTO `properties` (`serverId`, `type`, `id`, `key`, `value`) VALUES (:sid, :type, :gid, :key, :value)";
        }

        sql::command(this->handle->sql, sql,
                     variable{":sid", this->handle->getServerId()}, variable{":type", property::PropertyType::PROP_TYPE_GROUP}, variable{":gid", this->groupId()}, variable{":key", prop.type().name}, variable{":value", prop.value()})
                .executeLater().waitAndGetLater(LOG_SQL_CMD, {1, "future failed"});
    });
}

void Group::setPermissionManager(const std::shared_ptr<permission::v2::PermissionManager> &manager) {
	this->_permissions = manager;
	this->apply_properties_from_permissions();
}

void Group::apply_properties_from_permissions() {
	{
		auto permission = this->_permissions->permission_value_flagged(permission::i_icon_id);
		this->properties()[property::GROUP_ICONID] = permission.has_value ? permission.value : 0;
	}
	{
		auto permission = this->_permissions->permission_value_flagged(permission::i_group_show_name_in_tree);
		this->properties()[property::GROUP_NAMEMODE] = permission.has_value ? permission.value : 0;
	}
	{
		auto permission = this->_permissions->permission_value_flagged(permission::i_group_sort_id);
		this->properties()[property::GROUP_SORTID] = permission.has_value ? permission.value : 0;
	}
	{
		auto permission = this->_permissions->permission_value_flagged(permission::b_group_is_permanent);
		this->properties()[property::GROUP_SAVEDB] = permission.has_value ? permission.value : 0;
	}
}

Group::~Group() {
    delete this->_properties;
    memtrack::freed<Group>(this);
}

GroupManager::GroupManager(const shared_ptr<TSServer> &server, sql::SqlManager *sql, std::shared_ptr<GroupManager> root) : server(server), sql(sql), root(std::move(root)) { }

GroupManager::~GroupManager() {}

bool GroupManager::loadGroupFormDatabase(GroupId id) {
    if(id == 0){
        this->groups.clear();

        auto res = sql::command(this->sql, "SELECT * FROM `groups` WHERE `serverId` = :sid", variable{":sid", this->getServerId()}).query(&GroupManager::insertGroupFromDb, this);
        LOG_SQL_CMD(res);

        return true;
    } else {
        for(const auto &e : this->groups)
            if(e->groupId() == id){
                this->groups.erase(find(this->groups.begin(), this->groups.end(), e));
                break;
            }
        auto res = sql::command(this->sql, "SELECT * FROM `groups` WHERE `serverId` = :sid AND `groupId` = :gid",
                                variable{":sid", this->getServerId()}, variable{":gid", id}).query(&GroupManager::insertGroupFromDb, this);
        auto fn = LOG_SQL_CMD;
        fn(res);
        return res;
    }
}

std::vector<std::shared_ptr<Group>> GroupManager::availableGroups(bool root) {
	std::vector<std::shared_ptr<Group>> response;
	for(const auto& group : this->groups)
		response.push_back(group);
	if(root && this->root){
		auto elm = this->root->availableGroups();
		for(const auto& e : elm)
			response.push_back(e);
	}
	return response;
}

std::vector<std::shared_ptr<Group>> GroupManager::availableServerGroups(bool root){
	std::vector<std::shared_ptr<Group>> response;
	for(const auto& group : this->groups)
		if(group->target() == GroupTarget::GROUPTARGET_SERVER)
			response.push_back(group);
	if(root && this->root){
		auto elm = this->root->availableServerGroups();
		for(const auto& e : elm)
			response.push_back(e);
	}
	return response;
}

std::vector<std::shared_ptr<Group>> GroupManager::availableChannelGroups(bool root) {
	std::vector<std::shared_ptr<Group>> response;
	for(const auto& group : this->groups)
		if(group->target() == GroupTarget::GROUPTARGET_CHANNEL)
			response.push_back(group);
	if(root && this->root){
		auto elm = this->root->availableChannelGroups(true);
		for(const auto& e : elm)
			response.push_back(e);
	}
	return response;
}

int GroupManager::insertGroupFromDb(int count, char **values, char **column) {
    GroupId groupId = 0;
    auto target = (GroupTarget) 0xff;
    auto type = (GroupType) 0xff;
    std::string targetName;

    for(int index = 0; index < count; index++){
        if(strcmp(column[index], "target") == 0)
            target = (GroupTarget) stoll(values[index]);
        else if(strcmp(column[index], "type") == 0)
            type = (GroupType) stoll(values[index]);
        else if(strcmp(column[index], "groupId") == 0)
            groupId = (GroupType) stoll(values[index]);
        else if(strcmp(column[index], "displayName") == 0)
            targetName = values[index];
        else if(strcmp(column[index], "serverId") == 0);
        else cerr << "Invalid group table row " << column[index] << endl;
    }

    if(groupId == 0 || target == 0xff || type == 0xff || targetName.empty()) {
        logCritical(this->getServerId(), "Found invalid group ad database! (GroupId " + to_string(groupId) + ", Target " + to_string(target) + ", Type " + to_string(type) + ", Name '" + targetName + "')");
        return 0;
    }
    /*
    assert(groupId != 0);
    assert(target != 0xff);
    assert(type != 0xff);
    assert(!targetName.empty());
    */

    shared_ptr<Group> group = std::make_shared<Group>(this, target, type, groupId);

    /*
    auto res = sql::command(this->sql, "SELECT `key`, `value` FROM `properties` WHERE `serverId` = :sid AND `type` = :type AND `id` = :gid",
    variable{":sid", this->getServerId()}, variable{":type", property::PROP_TYPE_GROUP}, variable{":gid", group->groupId()}).query([this](Group* g, int length, char** values, char** columns){
        string key, value;
        for(int index = 0; index < length; index++)
            if(strcmp(columns[index], "key") == 0)
                key = values[index];
            else if(strcmp(columns[index], "value") == 0)
                value = values[index];

	    auto info = property::info<property::GroupProperties>(key);
	    if(info == property::GROUP_UNDEFINED) {
		    logError(this->getServerId(), "Invalid property for group: " + key);
		    return 0;
	    }

        auto prop = g->properties()[info.property];
        prop.setDbReference(true);
        prop.value(value, false);
        return 0;
    }, group.get());
    auto print = LOG_SQL_CMD;
    print(res);
     */
    //FIXME load group properties view database helper (or drop it full because no saved properties)

    group->properties()[property::GROUP_NAME] = targetName;

    group->setPermissionManager(serverInstance->databaseHelper()->loadGroupPermissions(this->server.lock(), group->groupId()));

    debugMessage(this->getServerId(), "Push back group -> " + to_string(group->groupId()) + " - " + group->name());
    this->groups.push_back(group);

    auto iconId = (IconId) group->icon_id();
    if(iconId != 0 && serverInstance && serverInstance->getFileServer() && !serverInstance->getFileServer()->iconExists(this->server.lock(), iconId)) {
        logMessage(this->getServerId(), "[FILE] Missing group icon (" + to_string(iconId) + ").");
        if(config::server::delete_missing_icon_permissions) group->permissions()->set_permission(permission::i_icon_id, {0, 0}, permission::v2::delete_value, permission::v2::do_nothing);
    }
    return 0;
}

void GroupManager::handleChannelDeleted(std::shared_ptr<BasicChannel>  channel) {
    cacheLock.lock();
    for(const auto &entry : this->cachedClients)
        entry->channelGroups.erase(channel->channelId());
    cacheLock.unlock();
}

bool GroupManager::isLocalGroup(std::shared_ptr<Group> gr) {
    return std::find(this->groups.begin(), this->groups.end(), gr) != this->groups.end();
}

std::shared_ptr<Group> GroupManager::defaultGroup(GroupTarget type, bool enforce_property) {
	threads::MutexLock lock(this->cacheLock);
    if(this->groups.empty()) return nullptr;

	auto server = this->server.lock();
	auto id =
			server ?
			server->properties()[type == GroupTarget::GROUPTARGET_SERVER ? property::VIRTUALSERVER_DEFAULT_SERVER_GROUP : property::VIRTUALSERVER_DEFAULT_CHANNEL_GROUP].as_save<GroupId>() :
			serverInstance->properties()[property::SERVERINSTANCE_GUEST_SERVERQUERY_GROUP].as_save<GroupId>();
	auto group = this->findGroupLocal(id);
	if(group || enforce_property) return group;

    for(auto elm : this->groups)
        if(elm->target() == type)
            return elm;

    return nullptr; //Worst case!
}

std::shared_ptr<Group> GroupManager::findGroup(GroupId groupId) {
    auto result = this->findGroupLocal(groupId);
	if(!result && this->root) result = this->root->findGroup(groupId);
    return result;
}

std::shared_ptr<Group> GroupManager::findGroupLocal(GroupId groupId) {
	for(const auto& elm : this->groups)
		if(elm->groupId() == groupId) return elm;
	return nullptr;
}

std::vector<std::shared_ptr<Group>> GroupManager::findGroup(GroupTarget target, std::string name) {
    vector<shared_ptr<Group>> res;
    for(const auto &elm : this->groups)
        if(elm->name() == name && elm->target() == target) res.push_back(elm);
    if(this->root) {
        auto r = root->findGroup(target, name);
        for(const auto &e : r) res.push_back(e);
    }
    return res;
}

ServerId GroupManager::getServerId() {
	auto l = this->server.lock();
	return l ? l->getServerId() : 0;
}

std::shared_ptr<Group> GroupManager::createGroup(GroupTarget target, GroupType type, std::string name) {
    if(type != GROUP_TYPE_NORMAL && this->root) return root->createGroup(target, type, name);

	auto rawId = generateGroupId(this->sql);
	if(rawId <= 0) {
		logError(this->getServerId(), "Could not create a new group! ({})", "Could not generate group id");
		return nullptr;
	}
    auto groupId = (GroupId) rawId;
    auto res = sql::command(this->sql, "INSERT INTO `groups` (`serverId`, `groupId`, `target`, `type`, `displayName`) VALUES (:sid, :gid, :target, :type, :name)",
    variable{":sid", this->getServerId()}, variable{":gid", groupId}, variable{":target", target}, variable{":type", type}, variable{":name", name}).execute();
    auto print = LOG_SQL_CMD;
    print(res);
    if(!res) return nullptr;

    std::shared_ptr<Group> group = std::make_shared<Group>(this, target, type, groupId);
    group->properties()[property::GROUP_NAME] = name;
    group->setPermissionManager(serverInstance->databaseHelper()->loadGroupPermissions(this->server.lock(), group->groupId()));
    this->groups.push_back(group);
    return group;
}

bool GroupManager::copyGroup(std::shared_ptr<Group> group, GroupType type, std::string name, ServerId targetServerId) {
	auto group_server = group->handle->getServerId();
    auto groupId = generateGroupId(this->sql);

    auto print = LOG_SQL_CMD;
    auto res = sql::command(this->sql, "INSERT INTO `permissions` (`serverId`, `type`, `id`, `channelId`, `permId`, `value`, `grant`) SELECT :tsid AS `serverId`, `type`, :target AS `id`, 0 AS `channelId`, `permId`, `value`,`grant` FROM `permissions` WHERE `serverId` = :ssid AND `type` = :type AND `id` = :source",
                 variable{":target", groupId}, variable{":ssid", group_server}, variable{":tsid", targetServerId}, variable{":source", group->groupId()}, variable{":type", SQL_PERM_GROUP}).execute();
    print(res);

    //Properties not used currently
    res = sql::command(this->sql, "INSERT INTO `properties` (`serverId`, `type`, `id`, `key`, `value`) SELECT :tsid AS `serverId`, `type`, :target AS `id`, `key`, `value` FROM `properties` WHERE `serverId` = :ssid AND `type` = :type AND `id` = :source",
                       variable{":target", groupId}, variable{":ssid", group_server}, variable{":tsid", targetServerId}, variable{":source", group->groupId()}, variable{":type", property::PropertyType::PROP_TYPE_GROUP}).execute();
    print(res);

    res = sql::command(this->sql, "INSERT INTO `groups` (`serverId`, `groupId`, `target`, `type`, `displayName`) VALUES (:sid, :gid, :target, :type, :name)",
        variable{":sid", targetServerId}, variable{":gid", groupId}, variable{":target", group->target()}, variable{":type", type}, variable{":name", name}).execute();
    print(res);

	if(targetServerId == (this->getServerId()))
        this->loadGroupFormDatabase(groupId);
	else if(this->root)
		this->root->loadGroupFormDatabase(groupId);
    return true;
}

bool GroupManager::copyGroupPermissions(const shared_ptr<Group> &source, const shared_ptr<Group> &target) {
	auto targetServer = target->handle->getServerId();
	auto sourceServer = source->handle->getServerId();

	auto res = sql::command(this->sql, "DELETE FROM `permissions` WHERE `serverId` = :sid AND `type` = :type AND `id` = :id", variable{":sid", this->getServerId()}, variable{":type", SQL_PERM_GROUP}, variable{":id", target->groupId()}).execute();
	LOG_SQL_CMD(res);

    res = sql::command(this->sql, "INSERT INTO `permissions` (`serverId`, `type`, `id`, `channelId`, `permId`, `value`, `grant`) SELECT :tsid AS `serverId`, `type`, :target AS `id`, 0 AS `channelId`, `permId`, `value`,`grant` FROM `permissions` WHERE `serverId` = :ssid AND `type` = :type AND `id` = :source",
                            variable{":ssid", sourceServer}, variable{":tsid", targetServer}, variable{":type", SQL_PERM_GROUP}, variable{":source", source->groupId()}, variable{":target", target->groupId()}).execute();

	target->setPermissionManager(serverInstance->databaseHelper()->loadGroupPermissions(target->handle->server.lock(), target->groupId()));
    LOG_SQL_CMD(res);
	return true;
}

bool GroupManager::reloadGroupPermissions(std::shared_ptr<Group> group) {
    if(!isLocalGroup(group)){
        if(this->root) return this->root->reloadGroupPermissions(group);
        return false;
    }

    group->setPermissionManager(serverInstance->databaseHelper()->loadGroupPermissions(this->server.lock(), group->groupId()));
    return true;
}

bool GroupManager::renameGroup(std::shared_ptr<Group> group, std::string name) {
    if(!isLocalGroup(group)){
        if(this->root) return this->root->renameGroup(group, name);
        return false;
    }

    //    CREATE_TABLE("groups", "`serverId` INT NOT NULL, `groupId` INTEGER, `target` INT, `type` INT, `displayName` TEXT");
    group->properties()[property::GROUP_NAME] = name;
    sql::command(this->sql, "UPDATE `groups` SET `displayName` = :name WHERE `serverId` = :sid AND `groupId` = :gid AND `target` = :target",
    variable{":name", name}, variable{":gid", group->groupId()}, variable{":target", group->target()}, variable{":sid", this->getServerId()}).executeLater().waitAndGetLater(LOG_SQL_CMD, {-1, "failed"});
    return true;
}

bool GroupManager::deleteAllGroups() {
	LOG_SQL_CMD(sql::command(this->sql, "DELETE FROM `groups` WHERE `serverId` = :sid", variable{":sid", this->getServerId()}).execute());
	LOG_SQL_CMD(sql::command(this->sql, "DELETE FROM `assignedGroups` WHERE `serverId` = :sid", variable{":sid", this->getServerId()}).execute());
	LOG_SQL_CMD(sql::command(this->sql, "DELETE FROM `permissions` WHERE `serverId` = :sid AND `type` = :type", variable{":sid", this->getServerId()}, variable{":type", SQL_PERM_GROUP}).execute());
	{
		threads::MutexLock lock(this->cacheLock);
		for(const auto& entry : this->cachedClients) {
			threads::MutexLock lock_entry(entry->lock);
			bool iterate = true;
			while(iterate) {
				iterate = false;
				for(const auto& assignment : entry->channelGroups) {
					if(std::find(this->groups.begin(), this->groups.end(), assignment.second->group) != this->groups.end()) {
						entry->channelGroups.erase(assignment.first);
						iterate = true;
						break;
					}
				}
			}

			entry->serverGroups.erase(std::remove_if(entry->serverGroups.begin(), entry->serverGroups.end(), [&](const shared_ptr<GroupAssignment>& assignment){
				return std::find(this->groups.begin(), this->groups.end(), assignment->group) != this->groups.end();
			}), entry->serverGroups.end());
		}
	}
	this->groups.clear();
	return true;
}

bool GroupManager::deleteGroup(std::shared_ptr<Group> group) {
    if(!isLocalGroup(group)){
        if(this->root) return this->root->deleteGroup(group);
        return false;
    }

    this->groups.erase(std::find(this->groups.begin(), this->groups.end(), group));

    bool flag_sql = false;
    auto res = sql::command(this->sql, "DELETE FROM `groups` WHERE `serverId` = :sid AND `groupId` = :gid", variable{":sid", this->getServerId()}, variable{":gid", group->groupId()}).execute();
	LOG_SQL_CMD(res);
	flag_sql |= !res;

    res = sql::command(this->sql, "DELETE FROM `assignedGroups` WHERE `serverId` = :sid AND `groupId` = :gid", variable{":sid", this->getServerId()}, variable{":gid", group->groupId()}).execute();
	LOG_SQL_CMD(res);
	flag_sql |= !res;

	flag_sql &= serverInstance->databaseHelper()->deleteGroupPermissions(this->server.lock(), group->groupId());
	if(flag_sql)
		logError(this->getServerId(), "Could not delete group {} ({}) from database. May leader to invalid data", group->name(), group->groupId());

    this->cacheLock.lock();
    for(const auto &entry : this->cachedClients){
    	bool iterate = true;
    	while(iterate) {
		    iterate = false;
		    for(const auto &assignment : entry->serverGroups){
			    if(assignment->group == group){
				    entry->serverGroups.erase(std::find(entry->serverGroups.begin(), entry->serverGroups.end(), assignment));
				    iterate = true;
				    break;
			    }
		    }

	    }
	    iterate = true;
	    while(iterate) {
		    iterate = false;
		    for(const auto& pair : entry->channelGroups){
			    if(pair.second->group == group){
				    entry->channelGroups.erase(pair.first);
				    iterate = true;
				    break;
			    }
		    }
	    }
    }
    this->cacheLock.unlock();
    return true;
}

int64_t GroupManager::generateGroupId(sql::SqlManager* sql) {
	int64_t hightestGroupId = 0;
    sql::command(sql, "SELECT `groupId` FROM `groups` ORDER BY `groupId` DESC LIMIT 1").query([](int64_t* ptr, int, char** values, char**){
        *ptr = stoul(values[0]);
        return 0;
    }, &hightestGroupId);
    return hightestGroupId + 1;
}

std::deque<property::ClientProperties> GroupManager::update_server_group_property(const shared_ptr<server::ConnectedClient> &client, bool channel_lock) {
	std::deque<property::ClientProperties> changed;

	//Server groups
	{
		auto groups = this->getServerGroups(client->getClientDatabaseId(), client->getType());
		string group_string;
		for(const auto& group : groups)
			if(group_string.empty()) group_string += to_string(group->group->groupId());
			else group_string += "," + to_string(group->group->groupId());
		if(client->properties()[property::CLIENT_SERVERGROUPS] != group_string) {
			client->properties()[property::CLIENT_SERVERGROUPS] = group_string;
			changed.push_back(property::CLIENT_SERVERGROUPS);

			unique_lock chan_lock(client->channel_lock, defer_lock);
			if(channel_lock)
				chan_lock.lock();

			client->cached_server_groups.clear();
			client->cached_server_groups.reserve(groups.size());
			for(const auto& group : groups)
				client->cached_server_groups.push_back(group->group->groupId());
		}

	}

	//Channel groups
	if(client->getChannel()){
		shared_ptr<GroupAssignment> group = this->getChannelGroup(client->getClientDatabaseId(), client->getChannel(), true);
		if(client->properties()[property::CLIENT_CHANNEL_GROUP_INHERITED_CHANNEL_ID] != group->channelId) {
			client->properties()[property::CLIENT_CHANNEL_GROUP_INHERITED_CHANNEL_ID] = group->channelId;
			changed.push_back(property::CLIENT_CHANNEL_GROUP_INHERITED_CHANNEL_ID);
		}
		if(client->properties()[property::CLIENT_CHANNEL_GROUP_ID] != group->group->groupId()) {
			client->properties()[property::CLIENT_CHANNEL_GROUP_ID] = group->group->groupId();
			changed.push_back(property::CLIENT_CHANNEL_GROUP_ID);

			unique_lock chan_lock(client->channel_lock, defer_lock);
			if(channel_lock)
				chan_lock.lock();

			client->cached_channel_group = group->group->groupId();
		}
	}

	if(!changed.empty())
		client->join_state_id++; /* groups have changed :) */

	return changed;
}

void GroupManager::cleanupAssignments(ClientDbId client) {
	if(this->root)
		this->root->cleanupAssignments(client);

    for(const auto& assignment : this->getAssignedServerGroups(client)) {
		if(!assignment->group->is_permanent())
			this->removeServerGroup(client, assignment->group);
    }
}

template <typename DataType>
struct DBLoadCacheParmStruct {
    GroupManager* manager;
    DataType* data;
};


void GroupManager::enableCache(std::shared_ptr<server::ConnectedClient> client) {
    if(this->root)
    	this->root->enableCache(client);

    shared_ptr<CachedClient> entry = std::make_shared<CachedClient>();
    entry->client = client;

    DBLoadCacheParmStruct<CachedClient> parm = {this, entry.get()};

    auto res = sql::command(this->sql, "SELECT `groupId`, `channelId`, `until` FROM `assignedGroups` WHERE `serverId` = :sid AND `cldbid` = :cldbid", variable{":sid", this->getServerId()}, variable{":cldbid", client->getClientDatabaseId()}).query([&](DBLoadCacheParmStruct<CachedClient>* parms, int length, char** value, char** column) {
        shared_ptr<Group> group = nullptr;
        time_point<system_clock> until;
        ChannelId channelId = 0;

        for(int index = 0; index < length; index++){
            if(value[index] == nullptr) {
                logError(this->getServerId(), string() + "Invalid value at " + column[index]);
                continue;
            }
            if(strcmp(column[index], "groupId") == 0){
                group = parms->manager->findGroup(stoll(value[index]));
            } else if(strcmp(column[index], "until") == 0){
                until = time_point<system_clock>() + milliseconds(stoll(value[index]));
            } else if(strcmp(column[index], "channelId") == 0){
                channelId = stoll(value[index]);
            } else cerr << "Invalid column " << column[index] << endl;
        }
        if(!group)
            return 0;

        shared_ptr<GroupAssignment> assignment = std::make_shared<GroupAssignment>();
        assignment->group = group;
        assignment->until = until;
        assignment->parent = parms->data;
	    assignment->channelId = channelId;
	    assignment->server = this->getServerId();
        if(channelId == 0)
            parms->data->serverGroups.push_back(assignment);
        else parms->data->channelGroups[channelId] = assignment;
        return 0;
    }, &parm);

    this->cacheLock.lock();
    this->cachedClients.push_back(entry);
    this->cacheLock.unlock();
}

void GroupManager::disableCache(const shared_ptr<ConnectedClient> &client) {
    if(this->root) this->root->disableCache(client);

    threads::MutexLock lock(this->cacheLock);
    bool found = false;
    for(const auto& entry : this->cachedClients){
        if(entry->client == client){
            this->cachedClients.erase(std::find(this->cachedClients.begin(), this->cachedClients.end(), entry));
            found = true;
            break;
        }
    }
    if(!found)
        ;//debugMessage("Tried to attempt to delete a not existing cached manager. (" + manager->getDisplayName() + ")");
}

void GroupManager::clearCache() {
    if(this->root) this->root->clearCache();

    threads::MutexLock lock(cacheLock);
    this->cachedClients.clear();
}

bool GroupManager::isClientCached(const shared_ptr<ConnectedClient> &client) {
    {
        threads::MutexLock lock(cacheLock);
        for(const auto &entry : this->cachedClients){
            if(entry->client == client){
                return true;
            }
        }
    }

    if(this->root) return this->root->isClientCached(client);
    return false;
}

typedef std::vector<std::shared_ptr<GroupMember>> ResList;
std::vector<std::shared_ptr<GroupMember>> GroupManager::listGroupMembers(std::shared_ptr<Group> group, bool names) { //TODO juse inner join only on names = true
    if(!isLocalGroup(group)){
        if(this->root) return this->root->listGroupMembers(group, names);
        return {};
    }
    ResList result;

    sql::command(this->sql,
                 "SELECT assignedGroups.cldbid, assignedGroups.channelId, assignedGroups.until, clients.clientUid, clients.lastName FROM assignedGroups INNER JOIN clients ON (clients.cldbid = assignedGroups.cldbid AND clients.serverId = assignedGroups.serverId) WHERE assignedGroups.`serverId` = :sid AND `groupId` = :gid;",
                 variable{":sid", this->getServerId()}, variable{":gid", group->groupId()})
            .query([&](ResList* list, int columnCount, char** values, char** columnName){
        std::shared_ptr<GroupMember> member = std::make_shared<GroupMember>();
        member->displayName = "undefined";
        member->uid = "undefined";
        for(int index = 0; index < columnCount; index++){
            if(values[index] == nullptr) {
                logError(this->getServerId(), string() + "Invalid value at " + columnName[index]);
                continue;
            }
            if(strcmp(columnName[index], "cldbid") == 0)
                member->cldbId = stoll(values[index]);
            else if(strcmp(columnName[index], "until") == 0)
                member->until = time_point<system_clock>() + milliseconds(stoll(values[index]));
            else if(strcmp(columnName[index], "clientUid") == 0)
                member->uid = values[index];
            else if(strcmp(columnName[index], "lastName") == 0)
                member->displayName = values[index];
            else if(strcmp(columnName[index], "channelId") == 0)
                member->channelId = stoll(values[index]);
            else cerr << "Invalid column name " << columnName[index] << endl;
        }
        list->push_back(member);
        return 0;
    }, &result);
    return result;
}

typedef DBLoadCacheParmStruct<vector<std::shared_ptr<GroupAssignment>>> GAGroupCache;
vector<shared_ptr<GroupAssignment>> GroupManager::listGroupAssignments(ClientDbId cldbId) {
    vector<std::shared_ptr<GroupAssignment>> result;
    GAGroupCache parm = {this, &result};
    sql::result res;

    auto cached = resolveCached(cldbId);
    if(cached) {
	    {
		    threads::MutexLock l(cached->lock);
		    for(const auto &serverGroup : cached->serverGroups)
			    result.push_back(serverGroup);
		    for(auto& channelGroup : cached->channelGroups)
			    result.push_back(channelGroup.second);
	    }

        if(this->root){
            auto append = this->root->listGroupAssignments(cldbId);
            for(const auto &elm : append)
                result.push_back(elm);
        }

        return result;
    }


    res = sql::command(this->sql, "SELECT `groupId`, `until`, `channelId` FROM `assignedGroups` WHERE `serverId` = :sid AND `cldbid` = :cldbid", variable{":sid", this->getServerId()}, variable{":cldbid", cldbId}).query([&](GAGroupCache* parms, int length, char** value, char** column){
        shared_ptr<Group> group = nullptr;
        time_point<system_clock> until;
        uint64_t channelId = 0;

        for(int index = 0; index < length; index++){
            if(value[index] == nullptr) {
                logError(this->getServerId(), string() + "Invalid value at " + column[index]);
                continue;
            }
            if(strcmp(column[index], "groupId") == 0){
                group = parms->manager->findGroup(stoll(value[index]));
            } else if(strcmp(column[index], "until") == 0){
                until = time_point<system_clock>() + milliseconds(stoll(value[index]));
            } else if(strcmp(column[index], "channelId") == 0){
                channelId = stoll(value[index]);
            } else cerr << "Invalid column " << column[index] << endl;
        }
        if(!group)
            return 0;

        shared_ptr<GroupAssignment> assignment = std::make_shared<GroupAssignment>();
        assignment->parent = nullptr;
        assignment->group = group;
        assignment->until = until;
        assignment->channelId = channelId;
        assignment->server = this->getServerId();
        parms->data->push_back(assignment);
        return 0;
    }, &parm);
    (LOG_SQL_CMD)(res);

    if(this->root){
        auto append = this->root->listGroupAssignments(cldbId);
        for(const auto &elm : append)
            result.push_back(elm);
    }

    return result;
}

std::shared_ptr<CachedClient> GroupManager::resolveCached(ClientDbId cldbId) {
    threads::MutexLock lock(this->cacheLock);
    for(const auto& cl : this->cachedClients)
        if(cl->client->getClientDatabaseId() == cldbId){
            return cl;
        }
    return nullptr;
}

typedef DBLoadCacheParmStruct<std::vector<std::shared_ptr<GroupAssignment>>> SGroupCache;
std::vector<std::shared_ptr<GroupAssignment>> GroupManager::getAssignedServerGroups(ClientDbId cldbid) {
	auto cached = this->resolveCached(cldbid);
	sql::result res;
	std::vector<std::shared_ptr<GroupAssignment>> result;
	if(this->root) {
		auto root = this->root->getAssignedServerGroups(cldbid);
		result.insert(result.begin(), root.begin(), root.end());
	}

	SGroupCache parm = {this, &result};

	if(cached) {
		threads::MutexLock l(cached->lock);
		for(const auto &elm : cached->serverGroups) result.push_back(elm);
		return result;
	}

	debugMessage("DB query groups! for -> " + to_string(cldbid) + " - server " + to_string(this->getServerId()));

	res = sql::command(this->sql, "SELECT `groupId`, `until` FROM `assignedGroups` WHERE `serverId` = :sid AND `cldbid` = :cldbid AND `channelId` = 0", variable{":sid", this->getServerId()}, variable{":cldbid", cldbid}).query([&](SGroupCache* parms, int length, char** value, char** column){
		shared_ptr<Group> group = nullptr;
		time_point<system_clock> until;

		for(int index = 0; index < length; index++){
			if(value[index] == nullptr) {
				logError(this->getServerId(), string() + "Invalid value at " + column[index]);
				continue;
			}
			if(strcmp(column[index], "groupId") == 0 && value[index] != nullptr){
				group = parms->manager->findGroup(stoll(value[index]));
			} else if(strcmp(column[index], "until") == 0){
				until = time_point<system_clock>() + milliseconds(stoll(value[index] == nullptr ? "0" : value[index]));
			} else cerr << "Invalid column " << column[index] << endl;
		}
		if(!group)
			return 0;

		shared_ptr<GroupAssignment> assignment = std::make_shared<GroupAssignment>();
		assignment->parent = nullptr;
		assignment->group = group;
		assignment->until = until;
		assignment->server = this->getServerId();
		parms->data->push_back(assignment);
		return 0;
	}, &parm);
	LOG_SQL_CMD(res);
	return result;
}

std::vector<std::shared_ptr<GroupAssignment>> GroupManager::getServerGroups(ClientDbId cldbid, server::ClientType type) {
    auto result = this->getAssignedServerGroups(cldbid);
	if(result.empty()) return this->defaultServerGroupGroupAssignments(cldbid, type);
	return result;
}

std::vector<std::shared_ptr<GroupAssignment>> GroupManager::defaultServerGroupGroupAssignments(ClientDbId client, ClientType type) {
	std::vector<std::shared_ptr<GroupAssignment>> result;
	if(type == ClientType::CLIENT_QUERY && this->root) {
		auto root = this->root->defaultServerGroupGroupAssignments(client, type);
		result.insert(result.begin(), root.begin(), root.end());
	} else if(type == ClientType::CLIENT_MUSIC) {
		threads::MutexLock lock(this->cacheLock);

		auto server = this->server.lock();
		auto id =
				server ?
				server->properties()[property::VIRTUALSERVER_DEFAULT_MUSIC_GROUP].as_save<GroupId>() :
				serverInstance->properties()[property::SERVERINSTANCE_TEMPLATE_MUSICDEFAULT_GROUP].as_save<GroupId>();
		auto group = this->findGroupLocal(id);
		if(group) {
			result.push_back(std::make_shared<GroupAssignment>(nullptr, this->getServerId(), 0, group, time_point<system_clock>()));
			return result;
		}
	}
	result.push_back(std::make_shared<GroupAssignment>(nullptr, this->getServerId(), 0, this->defaultGroup(GroupTarget::GROUPTARGET_SERVER), time_point<system_clock>()));
	return result;
}

typedef DBLoadCacheParmStruct<std::shared_ptr<GroupAssignment>> CGroupCache;
std::shared_ptr<GroupAssignment> GroupManager::getChannelGroupExact(ClientDbId cldbId, const std::shared_ptr<BasicChannel>& channel, bool assign_default) {
	auto cached = resolveCached(cldbId);
	if(cached) {
		threads::MutexLock l(cached->lock);
		if(cached->channelGroups.count(channel->channelId()) > 0) {
			return cached->channelGroups[channel->channelId()];
		} else
			return assign_default ? this->defaultChannelGroupAssignment(cldbId, channel) : nullptr;
	}

	std::shared_ptr<GroupAssignment> result;
	CGroupCache parm = {this, &result};
	auto res = sql::command(this->sql, "SELECT `groupId`, `until` FROM `assignedGroups` WHERE `serverId` = :sid AND `cldbid` = :cldbid AND `channelId` = :chid", variable{":sid", this->getServerId()}, variable{":cldbid", cldbId}, variable{":chid", channel->channelId()}).query([&](CGroupCache* parms, int length, char** value, char** column){
		shared_ptr<Group> group = nullptr;
		time_point<system_clock> until;

		for(int index = 0; index < length; index++){
			if(value[index] == nullptr) {
				logError(this->getServerId(), string() + "Invalid value at " + column[index]);
				continue;
			}
			if(strcmp(column[index], "groupId") == 0){
				group = parms->manager->findGroup(stoll(value[index]));
			} else if(strcmp(column[index], "until") == 0){
				until = time_point<system_clock>() + milliseconds(stoll(value[index]));
			} else cerr << "Invalid column " << column[index] << endl;
		}
		if(!group)
			return 0;

		shared_ptr<GroupAssignment> assignment = std::make_shared<GroupAssignment>();
		assignment->parent = nullptr;
		assignment->group = group;
		assignment->until = until;
		assignment->server = this->getServerId();
		assignment->channelId = channel->channelId();
		*parms->data = assignment;
		return 0;
	}, &parm);
	(LOG_SQL_CMD)(res);

	return !result && assign_default ? this->defaultChannelGroupAssignment(cldbId, channel) : result;
}

std::shared_ptr<GroupAssignment> GroupManager::getChannelGroup(ClientDbId cldbId, const shared_ptr<BasicChannel> &channel, bool assign_default) {
	shared_ptr<GroupAssignment> group;
	std::shared_ptr<BasicChannel> inheritance_channel = channel;
	while(inheritance_channel && !group) {
		group = this->getChannelGroupExact(cldbId, inheritance_channel, false);
		if(!group) {
			auto inheritance = inheritance_channel->permissions()->permission_value_flagged(permission::b_channel_group_inheritance_end);
			if(inheritance.has_value && inheritance.value == 1)
				break;

			inheritance_channel = inheritance_channel->parent();
		}
	}
	return !group && assign_default ? this->defaultChannelGroupAssignment(cldbId, channel) : group;
}

std::shared_ptr<GroupAssignment> GroupManager::defaultChannelGroupAssignment(ClientDbId cldbId, const std::shared_ptr<BasicChannel> &channel) {
	return std::make_shared<GroupAssignment>(nullptr, this->getServerId(), channel->channelId(), this->defaultGroup(GroupTarget::GROUPTARGET_CHANNEL), time_point<system_clock>());
}

void GroupManager::addServerGroup(ClientDbId cldbId, std::shared_ptr<Group> group, time_point<system_clock> until) {
    /*
    if(!this->isLocalGroup(group)) {
        if(this->root) this->root->addServerGroup(cldbId, group, until);
        return;
    }
    if(hasServerGroup(cldbId, group)) return;
    */

    auto cached = resolveCached(cldbId);
    if(cached) {
	    threads::MutexLock l(cached->lock);
	    cached->serverGroups.push_back(std::make_shared<GroupAssignment>(cached.get(), this->getServerId(), 0, group, until));
    }

    sql::command(this->sql, "INSERT INTO `assignedGroups` (`serverId`, `cldbid`, `groupId`, `channelId`, `until`) VALUES (:sid, :cldbid, :gid, :chid, :until)",
                 variable{":sid", this->getServerId()},
                 variable{":cldbid", cldbId},
                 variable{":gid", group->groupId()},
                 variable{":chid", 0},
                 variable{":until", time_point_cast<milliseconds>(until).time_since_epoch().count()})
            .executeLater().waitAndGetLater(LOG_SQL_CMD, {1, "future failed"});
}

void GroupManager::removeServerGroup(ClientDbId cldbId, std::shared_ptr<Group> group) {
    if(!this->hasServerGroupAssigned(cldbId, group)) return;
    auto cached = resolveCached(cldbId);
    if(cached) {
	    threads::MutexLock l(cached->lock);
        for(const auto &entry : cached->serverGroups)
            if(entry->group == group){
                cached->serverGroups.erase(std::find(cached->serverGroups.begin(), cached->serverGroups.end(), entry));
                break;
            }
    }

    sql::command(this->sql, "DELETE FROM `assignedGroups` WHERE `serverId` =  :sid AND `cldbid` = :cldbid AND `groupId` = :gid AND `channelId` = :chid",
                 variable{":sid", this->getServerId()},
                 variable{":cldbid", cldbId},
                 variable{":gid", group->groupId()},
                 variable{":chid", 0})
            .executeLater().waitAndGetLater(LOG_SQL_CMD, {1, "future failed"});
}

void GroupManager::setChannelGroup(ClientDbId cldbId, std::shared_ptr<Group> group, std::shared_ptr<BasicChannel> channel, time_point<system_clock> until) {
	auto old_group = getChannelGroupExact(cldbId, channel, false);
	if(old_group) {
		if(old_group->group == group) return;
	} else if(!group) return;

	auto default_group = !group || group == this->defaultGroup(GroupTarget::GROUPTARGET_CHANNEL);
    auto cached = resolveCached(cldbId);
    if(cached) {
	    threads::MutexLock l(cached->lock);
	    if(default_group)
		    cached->channelGroups.erase(channel->channelId());
	    else
	        cached->channelGroups[channel->channelId()] = std::make_shared<GroupAssignment>(cached.get(), this->getServerId(), channel->channelId(), group, until);
    }

    sql::command(this->sql, "DELETE FROM `assignedGroups` WHERE `serverId` =  :sid AND `cldbid` = :cldbid AND `channelId` = :chid",
                 variable{":sid", this->getServerId()},
                 variable{":cldbid", cldbId},
                 variable{":chid", channel->channelId()})
            .executeLater().waitAndGetLater(LOG_SQL_CMD, {1, "future failed"});

	if(!default_group) {
		sql::command(this->sql, "INSERT INTO `assignedGroups` (`serverId`, `cldbid`, `groupId`, `channelId`, `until`) VALUES (:sid, :cldbid, :gid, :chid, :until)",
		             variable{":sid", this->getServerId()},
		             variable{":cldbid", cldbId},
		             variable{":gid", group->groupId()},
		             variable{":chid", channel->channelId()},
		             variable{":until", time_point_cast<milliseconds>(until).time_since_epoch().count()})
				.executeLater().waitAndGetLater(LOG_SQL_CMD, {1, "future failed"});
	}
}