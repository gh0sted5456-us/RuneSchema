#include "../include/Core/HelpyStallWatch.h"
#include <cstdlib>
#include <iostream>

using PS::HelpyStallWatch;
static void Check(bool value,const char* message){if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}}

int main(){
    using V=HelpyStallWatch::Verdict;
    HelpyStallWatch watch(1000);
    Check(watch.Update(false,100)==V::Responsive,"a responsive window is left alone");
    Check(watch.Update(true,200)==V::Hung&&watch.HungForMs(700)==500,"a hang is timed from when it was first seen");
    Check(watch.Update(true,1199)==V::Hung,"Helpy waits for the whole limit");
    Check(watch.Update(true,1200)==V::Exit,"a window hung for the whole limit makes Helpy exit");
    // Any responsive moment restarts the count: long but finite blocks (one desktop exchange) never add up.
    HelpyStallWatch broken(1000);
    Check(broken.Update(true,0)==V::Hung,"a hang that starts at tick zero still counts");
    Check(broken.Update(true,900)==V::Hung&&broken.Update(false,950)==V::Responsive&&broken.HungForMs(960)==0,"recovery clears the hang");
    Check(broken.Update(true,1000)==V::Hung&&broken.Update(true,1900)==V::Hung,"separate hangs are not added together");
    Check(broken.Update(true,2000)==V::Exit,"a new continuous hang reaches the limit on its own");
    // The default limit outlasts the longest legitimate window-thread block, one desktop exchange (20 seconds).
    Check(HelpyStallWatch::StallMs>20000&&HelpyStallWatch::ShutdownMs>=5000,"limits outlast a single desktop exchange");
    Check(HelpyStallWatch::ExitOnReopen(true)&&!HelpyStallWatch::ExitOnReopen(false),"reopening exits only a frozen Helpy");
    std::cout<<"Helpy exits after a continuous window hang or a reopen while frozen, and never for a recovered one.\n";
}
