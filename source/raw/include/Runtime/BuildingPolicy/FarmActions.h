#pragma once
#include "AdapterState.h"
#include <charconv>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

// Rules and request text for the farm calls offered to Lua. Nothing here touches the game.
namespace PS::Buildings::FarmActions {
// A normal "no" with a reason for the calling mod. Any other exception means the game no longer matches.
struct Refused:std::runtime_error {using std::runtime_error::runtime_error;};

enum class Op {Read,Water,Till,Plant,Compost,Harvest,Cure};
inline constexpr unsigned OpCount=7;
struct Request {Op op;uint64_t plot;std::optional<unsigned char> water;std::optional<uint16_t> plant;std::optional<unsigned char> compost;};

template<class T>std::optional<T> Whole(std::string_view text){
 T value{};auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),value);
 return error==std::errc{}&&end==text.data()+text.size()?std::optional{value}:std::nullopt;
}
// "Read <plot>", "Till <plot>", "Harvest <plot>", "Cure <plot>", "Water <plot> [water type]", "Compost <plot> [compost level]" or "Plant <plot> <plant number>".
inline Request Parse(std::string_view text){
 std::string_view part[3];unsigned count=0;
 while(true){
  if(count==3)throw Refused("unknown farm request");
  const auto space=text.find(' ');part[count++]=text.substr(0,space);
  if(space==text.npos)break;
  text.remove_prefix(space+1);
 }
 constexpr std::string_view names[]={"Read","Water","Till","Plant","Compost","Harvest","Cure"};
 unsigned op=0;while(op<OpCount&&part[0]!=names[op])++op;
 if(op==OpCount||count<2)throw Refused("unknown farm request");
 Request request{static_cast<Op>(op),0,{},{},{}};
 if((count==3&&request.op!=Op::Water&&request.op!=Op::Plant&&request.op!=Op::Compost)||(count==2&&request.op==Op::Plant))throw Refused("unknown farm request");
 const auto plot=Whole<uint64_t>(part[1]);
 if(!plot||!*plot)throw Refused("the plot id must be a whole number above 0");
 request.plot=*plot;
 if(count==3)switch(request.op){
 case Op::Water:request.water=Whole<unsigned char>(part[2]);if(!request.water)throw Refused("that water type does not exist");break;
 case Op::Plant:request.plant=Whole<uint16_t>(part[2]);if(!request.plant)throw Refused("that plant does not exist");break;
 case Op::Compost:request.compost=Whole<unsigned char>(part[2]);if(!request.compost)throw Refused("that compost level does not exist");break;
 default:break;
 }
 return request;
}

// EFarmPlotStage
inline const char* StageName(unsigned char stage){
 constexpr const char* names[]={"Idle","Planted","Harvestable","Weeds","Diseased","Dead"};
 return stage<6?names[stage]:"Unknown";
}
struct WaterState {unsigned char stage,index,progress;};
struct WaterRules {unsigned char rain,needed;int types;};
// The water type to write, or a refusal. Water type 0 is the game's "no water".
inline unsigned char ChooseWater(WaterState plot,WaterRules rules,std::optional<unsigned char> wanted){
 const auto index=wanted.value_or(rules.rain);
 if(!index||index>=rules.types)throw Refused("that water type does not exist");
 if(plot.stage!=0&&plot.stage!=1&&plot.stage!=4)throw Refused(std::string("this plot cannot be watered now: ")+StageName(plot.stage));
 if(plot.index&&plot.progress>=rules.needed)throw Refused("this plot is already watered");
 return index;
}

// Till and compost pass exactly what is still missing, so one call finishes the work and a byte cannot run over.
inline unsigned char Missing(unsigned char progress,unsigned char needed){
 if(!needed)throw std::runtime_error("Farm charge settings differ");
 return progress<needed?static_cast<unsigned char>(needed-progress):0;
}
// Charges for one finished dig. The game itself would also dig up a living crop; this call never does.
inline unsigned char ChooseTill(unsigned char stage,unsigned char progress,unsigned char needed){
 if(stage==0)throw Refused("this plot is already tilled");
 if(stage!=3&&stage!=5)throw Refused(std::string("this plot cannot be tilled now: ")+StageName(stage));
 const auto charges=Missing(progress,needed);if(!charges)throw std::runtime_error("Farm tilling progress differs");
 return charges;
}
inline void CheckPlant(unsigned char stage){if(stage!=0)throw Refused(std::string("this plot cannot be planted now: ")+StageName(stage));}
inline void CheckHarvest(unsigned char stage){if(stage!=2)throw Refused(std::string("this plot cannot be harvested now: ")+StageName(stage));}
inline void CheckCure(unsigned char stage){if(stage!=4)throw Refused(std::string("this plot is not diseased: ")+StageName(stage));}
struct CompostState {unsigned char stage,level,progress;};
struct CompostRules {unsigned char needed;int levels;};
struct CompostWork {unsigned char level,charges;};
// The game keeps the lower level when two kinds meet, so mixing would waste the better one. Level 1 is plain compost.
inline CompostWork ChooseCompost(CompostState plot,CompostRules rules,std::optional<unsigned char> wanted){
 const auto level=wanted.value_or(1);
 if(!level||level>=rules.levels)throw Refused("that compost level does not exist");
 if(plot.stage!=0&&plot.stage!=1&&plot.stage!=4)throw Refused(std::string("this plot cannot be composted now: ")+StageName(plot.stage));
 const auto charges=Missing(plot.progress,rules.needed);
 if(!charges)throw Refused("this plot is already composted");
 if(plot.level&&plot.level!=level)throw Refused("another compost level was already started on this plot");
 return {level,charges};
}

// "ok", "ok <data>" or "no <reason>". After a layout mismatch the adapter stays off until the game restarts.
template<class Work,class Report>std::string Answer(AdapterState& state,Work&& work,Report&& report){
 constexpr auto off="no this farm call is unavailable in this game version";
 if(state.Unavailable)return off;
 try{const std::string data=work();return data.empty()?"ok":"ok "+data;}
 catch(const Refused& reason){return std::string("no ")+reason.what();}
 catch(const std::exception& error){state.Unavailable=true;report(error.what());return off;}
}
}
