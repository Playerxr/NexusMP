/*****************************************************************************
 *  Compat StdInc.h pour compiler directement les sources non modifiées de
 *  upstream/mtasa-blue/Shared/mods/deathmatch/logic/ sur Linux et Android NDK.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Common.h"
#include "SharedUtil.h"
#include "CVector.h"
#include "CVector2D.h"
#include "CVector4D.h"
#include "CMatrix.h"
#include "CBox.h"
#include "CSphere.h"
#include "RTree.h"
#include "CIntrusiveDoubleLinkedList.h"
