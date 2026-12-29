// ORB_NAME is what people see, and the tag of the release on GitHub: v0.4.0.rc-1 is a first try,
// rc-2 the next, and v0.4.0 the version that works. ORB_BUILD is what the orb compares: a wireless
// update is offered only when it is higher. Raise it for everything that is published, tries too.
// host/release.py reads both from the built file.
#pragma once
#ifndef ORB_BUILD
#define ORB_BUILD 6
#endif
#define ORB_NAME "v0.5.0.rc-1"
constexpr int BUILD = ORB_BUILD;
