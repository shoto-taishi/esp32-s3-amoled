// The number of this firmware. A wireless update is offered only when its number is higher, so
// raise it for each release. host/release.py reads it from the built file.
#pragma once
#ifndef ORB_BUILD
#define ORB_BUILD 3
#endif
constexpr int BUILD = ORB_BUILD;
