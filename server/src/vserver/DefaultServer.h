#pragma once

#include "./VirtualServerBase.h"

namespace ts::server::vserver {
    class DefaultServer : public VirtualServerBase {
        public:

        private:
        protected:
            VirtualServerStartResult start_server_virtual_(ts::rwshared_lock<ts::rw_mutex> &lock, std::string &string) override;
            VirtualServerStartResult start_server_(ts::rwshared_lock<ts::rw_mutex> &lock, std::string &string) override;
            void stop_server_(ts::rwshared_lock<ts::rw_mutex> &lock) override;
    };
}