#pragma once
#include <optional>
namespace PS::MountUnlock {
// Unknown ownership never grants again; an already-owned mount never emits another unlock event.
template<class Read,class Grant> bool Ensure(Read&& read,Grant&& grant){
    const auto owned=read();if(!owned)return false;if(*owned)return true;
    if(!grant())return false;
    return read().value_or(false);
}
}
