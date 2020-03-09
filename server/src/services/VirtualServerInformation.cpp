//
// Created by WolverinDEV on 04/03/2020.
//

#include "./VirtualServerInformation.h"
#include "../vserver/VirtualServerBase.h"

using namespace ts::server::vserver;

InformationService::InformationService(ts::server::vserver::VirtualServerBase *handle) : virtual_server_{handle} {}
InformationService::~InformationService() {}

float InformationService::averagePing() {
    return -2;
}