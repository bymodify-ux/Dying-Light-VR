#include "physical_input_logic.h"
#include "../common/binds_logic.h"
#include <cstdio>
#include <limits>

static int checks=0,failures=0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n",__LINE__,#x); } } while(false)

int main()
{
    using namespace dlvr;
    PhysicalJumpPulse p;
    CHECK(!p.Suppress(false,false,true,0)); // Disabled is native pass-through.
    CHECK(p.Suppress(true,false,true,10)); // Enabling on a held A does not invent a new jump.
    CHECK(p.Suppress(true,false,true,1000));
    CHECK(!p.Suppress(true,false,false,1001));
    CHECK(!p.Suppress(true,false,true,1010));
    CHECK(!p.Suppress(true,false,true,1099));
    CHECK(p.Suppress(true,false,true,1100)); // Exactly 90ms.
    CHECK(p.Suppress(true,false,true,2000));
    CHECK(!p.Suppress(true,false,false,2001));
    CHECK(!p.Suppress(true,false,true,2010)); // Real release permits the next jump.
    CHECK(!p.Suppress(true,true,true,2020)); // Menus pass the physical button through.
    CHECK(p.Suppress(true,false,true,2030)); // Leaving a menu while held cannot restart it.
    CHECK(!p.Suppress(true,true,false,2040));
    CHECK(!p.Suppress(true,false,true,2050)); // Release was genuinely observed in the menu.
    CHECK(!p.Suppress(false,false,true,2060));
    CHECK(p.Suppress(true,false,true,2070));

    PhysicalJumpPulse rollback;
    CHECK(!rollback.Suppress(true,false,false,50));
    CHECK(!rollback.Suppress(true,false,true,100));
    CHECK(rollback.Suppress(true,false,true,99));
    CHECK(rollback.Suppress(true,false,true,110));

    PhysicalJumpPulse nearWrap;
    const auto max=(std::numeric_limits<std::uint64_t>::max)();
    CHECK(!nearWrap.Suppress(true,false,false,max-20));
    CHECK(!nearWrap.Suppress(true,false,true,max-10));
    CHECK(!nearWrap.Suppress(true,false,true,max));
    CHECK(nearWrap.Suppress(true,false,true,1));

    // Grip reservation has no locomotion ownership. Actual acquisition, then release,
    // must not let the still-held native A resume after the physical hold ends.
    PhysicalJumpPulse jump;
    PhysicalJumpReleaseLatch released;
    CHECK(!jump.Suppress(true,false,false,0));
    CHECK(!jump.Suppress(true,false,true,1));
    CHECK(!released.Suppress(false,false,true)); // Buffered grip only.
    CHECK(released.Suppress(true,false,true)); // Actual climb acquired.
    CHECK(released.Suppress(false,false,true)); // Climb released, A still held.
    CHECK(!released.Suppress(false,false,false));
    CHECK(!released.Suppress(false,false,true));
    CHECK(!released.Suppress(true,true,true)); // Menus retain original pass-through.

    // Use the actual bootstrap emitter and the two local binding rows.
    auto config=binds::Defaults();
    auto mapped=PadJumpBindings::FromGeneratedScript(binds::EmitScr(config));
    CHECK(mapped.cross && !mapped.stickUp && !mapped.stickDown);
    const char* local="_ACTION_JUMP EJoy__AXIS_RY,0,0,1 -\n"
                      "_ACTION_DUCK_TOGGLE EJoy__AXIS_RY,0,1,1 -\n";
    CHECK(binds::Parse(local,&config,nullptr)==0);
    const auto script=binds::EmitScr(config);
    mapped=PadJumpBindings::FromGeneratedScript(script);
    CHECK(!mapped.cross && mapped.stickUp && !mapped.stickDown);
    CHECK(script.find("_ACTION_DUCK_TOGGLE, EInputTarget_Player, EInputDevice_Analog, false, EJoy__AXIS_RY, true, true")!=std::string::npos);
    uint32_t buttons=0x6000u;
    unsigned char stickY=255;
    CHECK(!mapped.Down(buttons,stickY)); // A/B and crouch are not jump.
    mapped.Clear(buttons,stickY);
    CHECK(buttons==0x6000u && stickY==255);
    mapped.Press(buttons,stickY);
    CHECK(buttons==0x6000u && mapped.Down(buttons,stickY));
    mapped.Clear(buttons,stickY);
    CHECK(buttons==0x6000u && stickY==128 && !mapped.Down(buttons,stickY));
    CHECK(mapped.Down(0,89) && !mapped.Down(0,91));
    std::printf("physical_jump_pulse_test: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
