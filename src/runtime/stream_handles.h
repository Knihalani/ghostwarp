// stream_handles.h - Module: runtime. For src/api, which owns the handles.
#pragma once
#include "ghostwarp/ghostwarp.h"
#include "runtime/op.h"

namespace gw::rt {

// The handle under which the program knows the stream. Compiled stubs compare it with what the recorder expects (ghostwarp/fastpath.h), so launches on a stream
// without a handle are not recorded. Null before the handle dies.
void bind_stream_handle(StreamId s, gwStream handle);

}  // namespace gw::rt
