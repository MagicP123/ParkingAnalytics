#ifndef PARKING_PIPELINE_HPP
#define PARKING_PIPELINE_HPP

#include "parking/Config.hpp"

namespace parking {

class Pipeline {
public:
    explicit Pipeline(AppConfig config);

    int run();

private:
    AppConfig config_;
};

}

#endif
