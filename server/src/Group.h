#pragma once

#include <list>
#include <chrono>
#include <BasicChannel.h>
#include <ThreadPool/Mutex.h>
#include "PermissionManager.h"
#include "Properties.h"
#include "channel/ServerChannel.h"
#include "Definitions.h"
#include "Properties.h"
#include <sql/SqlQuery.h>

namespace ts {
    enum GroupType {
        GROUP_TYPE_TEMPLATE,
        GROUP_TYPE_NORMAL,
        GROUP_TYPE_QUERY //Only aplies for servergroups
    };

    enum GroupTarget {
        GROUPTARGET_SERVER,
        GROUPTARGET_CHANNEL
    };

    enum GroupNameMode {
        GROUP_NAMEMODE_HIDDEN,
        GROUP_NAMEMODE_BEFORE,
        GROUP_NAMEMODE_BEHIND
    };
}

DEFINE_TRANSFORMS(ts::GroupType, uint8_t);
DEFINE_TRANSFORMS(ts::GroupTarget, uint8_t);
DEFINE_TRANSFORMS(ts::GroupNameMode, uint8_t);