//
// Created by WolverinDEV on 03/03/2020.
//

#include "./VirtualServerBase.h"
#include <log/LogUtils.h>

using namespace ts::server::vserver;

bool VirtualServerBase::initialize(std::string &error) {
    //TODO?
    return true;
}

VirtualServerStartResult VirtualServerBase::start_server_virtual(std::string &error) {
    ts::rwshared_lock slock{this->status_mutex_, ts::rw_lock_exclusive};
    if(this->status_ != VirtualServerStatus::STOPPED)
        return VirtualServerStartResult::SERVER_IS_NOT_OFFLINE;
    slock.downgrade_lock();

    if(auto err = this->start_server_virtual_(slock, error); err != VirtualServerStartResult::SUCCESS)
        return err;

    if(auto err = slock.upgrade_lock(); err)
        logCritical(this->server_id(), "Failed to lock status lock after server virtual start. Ignoring it and still setting state to virtual!");

    this->status_ = VirtualServerStatus::VIRTUAL;
    return VirtualServerStartResult::SUCCESS;
}

VirtualServerStartResult VirtualServerBase::start_server(std::string &error) {
    ts::rwshared_lock slock{this->status_mutex_, ts::rw_lock_exclusive};

    if(this->status_ != VirtualServerStatus::VIRTUAL && this->status_ == VirtualServerStatus::STOPPED)
        return VirtualServerStartResult::SERVER_IS_NOT_OFFLINE;

    auto full_start = this->status_ == VirtualServerStatus::STOPPED;
    this->status_ = VirtualServerStatus::BOOTING;

    /* even if queries could be connected, a start from virtual should not lead to a crash! */
    slock.downgrade_lock();

    if(full_start)
        if(auto err = this->start_server_virtual_(slock, error); err != VirtualServerStartResult::SUCCESS)
            return err;

    if(auto err = this->start_server_(slock, error); err != VirtualServerStartResult::SUCCESS)
        return err;

    if(auto err = slock.upgrade_lock(); err)
        logCritical(this->server_id(), "Failed to lock status lock after server start. Ignoring it and still setting state to running!");

    this->status_ = VirtualServerStatus::RUNNING;
    return VirtualServerStartResult::SUCCESS;
}

VirtualServerStopResult VirtualServerBase::stop_server() {
    ts::rwshared_lock slock{this->status_mutex_, ts::rw_lock_shared};
    if(this->status_ != VirtualServerStatus::RUNNING && this->status_ != VirtualServerStatus::VIRTUAL)
        return VirtualServerStopResult::SERVER_IS_NOT_RUNNING;

    if(auto err = slock.upgrade_lock(); err)
        return VirtualServerStopResult::STATE_LOCK_FAILED;

    this->status_ = VirtualServerStatus::STOPPING;
    slock.downgrade_lock();
    this->stop_server_(slock);

    if(auto err = slock.upgrade_lock(); err)
        logCritical(this->server_id(), "Failed to lock status lock after server stop. Ignoring it and still setting state to stopped!");

    this->status_ = VirtualServerStatus::STOPPED;
    return VirtualServerStopResult::SUCCESS;
}

VirtualServerStartResult VirtualServerBase::start_server_(ts::rwshared_lock<ts::rw_mutex> &slock, std::string &error) {
    //TODO: Load server permissions, etc
}