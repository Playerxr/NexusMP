/*****************************************************************************
 *  Compat StdInc.h pour compiler directement les sources non modifiées de
 *  upstream/mtasa-blue/Client/mods/deathmatch/logic/ (CEvents.cpp, CElementArray.cpp)
 *  sur Linux (x86_64/arm64) et Android NDK (arm64-v8a/x86_64).
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#ifndef SHARED_UTIL_WITH_FAST_HASH_MAP
    #define SHARED_UTIL_WITH_FAST_HASH_MAP 1
#endif

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "Common.h"
#include "SharedUtil.h"
#include "CVector.h"
#include "CElementArray.h"
#include "CEvents.h"
