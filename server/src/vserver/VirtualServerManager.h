#pragma once

#include <string>

namespace ts::server::vserver {
    enum struct VirtualServerStartResult {

    };

    class VirtualServerManager {
        public:
            explicit VirtualServerManager();
            ~VirtualServerManager();

            bool initialize(std::string& /* error */);



        private:
    };
}