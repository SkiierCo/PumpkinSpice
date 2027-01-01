#pragma once
#include <cstdint>
struct AppHeapFallback{ ~AppHeapFallback(){} }; inline uint32_t AppHeapLargestFree(){return 0;} inline uint32_t TakeLastFailedAllocation(){return 0;}
