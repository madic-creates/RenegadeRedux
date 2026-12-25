// xwin splats SDK headers as SoftPub.h and softpub.h; NVIDIA Streamline's sl_security.h asks for Softpub.h,
// which a case-sensitive file system does not find. Forward to the lowercase name (clang-cl-xwin.cmake).
#pragma once
#include <softpub.h>
