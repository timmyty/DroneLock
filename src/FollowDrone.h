// Follow Drone, included in the original freecam's anonymous namespace.
// Script fiber owns input, natives and lifecycle. Camera/HUD read immutable copies.
struct DroneSample {
    bool active=false,menu=false,car=false,driving=false;
    bool locked=false,air=false,headingValid=false;
    bool fixed=false;    // follow is off: the camera keeps its place in the world
    float heading=0;
    uintptr_t craft=0;   // aircraft entity, read by the camera every frame
    unsigned id=0;
    ULONGLONG stamp=0,started=0;
    Vec4 target{};
    float strafe=0,forward=0,lift=0,pan=0,tilt=0,speed=1,zoom=0,bank=0;
    bool level=false;    // both bumpers, or the reset key: straighten the horizon
    bool aiming=false;   // the game's own aiming camera is on: gun or binoculars
    // When D-pad Down went down and when the start button did, in performance counts, and where the player was.
    LONGLONG heldAt=0,pressedAt=0;
    Vec4 heldTarget{},pressedTarget{};
};
// A mod that draws its own sight in a vehicle can say so in this process variable, as the tick count
// it is valid until. Nothing has to be installed for it: without the variable this is simply false.
bool sightInUse(ULONGLONG now){
    wchar_t v[32];
    const DWORD n=GetEnvironmentVariableW(L"VI_AIM_VIEW",v,32);
    if(!n||n>=32)return false;
    const auto until=wcstoull(v,nullptr,10);
    return now<until&&until-now<2000;
}
// A locked shot makes way while the player aims, and comes back shortly after.
struct StepAside {
    ULONGLONG until=0;bool on=false;
    bool step(bool locked,bool aiming,ULONGLONG now){
        if(!locked){until=0;on=false;return false;}
        if(aiming)until=now+150;
        const bool was=on;on=now<until;
        if(on!=was)logf("Follow Drone: %s",on?"aiming, locked shot steps aside":"aiming ended, locked shot is back");
        return on;
    }
};
SRWLOCK sampleLock=SRWLOCK_INIT;
DroneSample droneSample;
vise_handle_t droneHudId{};
std::atomic<bool> otherCamera{},abortFlight{};
// Checked read: a stale address fails instead of faulting, whichever compiler built this.
bool peek(uintptr_t at,void* out,size_t bytes){
    SIZE_T got=0;
    return at>0xFFFF&&ReadProcessMemory(GetCurrentProcess(),(const void*)at,out,bytes,&got)&&got==bytes;
}
// Prompt anchor as a share of the screen: right edge and centre of the bottom row.
std::atomic<float> promptRight{.975f},promptBottom{.835f};
// The button that starts the drone while D-pad Down is held.
std::atomic<WORD> startButton{XINPUT_GAMEPAD_RIGHT_THUMB};
void loadPromptPlace(){
    wchar_t path[MAX_PATH],w[64];
    swprintf(path,MAX_PATH,L"%lsDroneLock.ini",g_dir);
    auto read=[&](const wchar_t* name,std::atomic<float>& out,float low){
        GetPrivateProfileStringW(L"Prompts",name,L"",w,64,path);
        float v=w[0]?(float)_wtof(w):0.f;
        if(std::isfinite(v)&&v>=low&&v<=99.f)out.store(v/100.f);
    };
    read(L"RightPercent",promptRight,35.f);read(L"BottomPercent",promptBottom,12.f);
    GetPrivateProfileStringW(L"Controller",L"StartButton",L"R3",w,64,path);
    startButton.store(!_wcsicmp(w,L"X")?XINPUT_GAMEPAD_X:!_wcsicmp(w,L"Y")?XINPUT_GAMEPAD_Y:XINPUT_GAMEPAD_RIGHT_THUMB);
}
// World axes and position of the aircraft. Offsets and the handle lookup are the
// 1.0.2.1 ones VIper uses: rows at +40/+50/+60, position +70 with 32 m cells.
struct Rig { Vec4 right{},fwd{},up{},pos{}; };
bool goodRig(const Rig& r,const Vec4& nearTo){
    if(!finite3(r.right)||!finite3(r.fwd)||!finite3(r.up)||!finite3(r.pos))return false;
    auto unit=[](const Vec4& v){return fabsf(dot3(v,v)-1.f)<.02f;};
    if(!unit(r.right)||!unit(r.fwd)||!unit(r.up))return false;
    if(fabsf(dot3(r.right,r.fwd))>.02f||fabsf(dot3(r.right,r.up))>.02f||fabsf(dot3(r.fwd,r.up))>.02f)return false;
    float x=r.pos.x-nearTo.x,y=r.pos.y-nearTo.y,z=r.pos.z-nearTo.z;
    return x*x+y*y+z*z<60.f*60.f;
}
bool readRig(uintptr_t ent,const Vec4& nearTo,Rig& out){
    BYTE rows[0x40];
    if(!ent||!peek(ent+0x40,rows,sizeof rows))return false;
    memcpy(&out.right,rows,12);memcpy(&out.fwd,rows+0x10,12);
    memcpy(&out.up,rows+0x20,12);memcpy(&out.pos,rows+0x30,12);
    short cell[2];memcpy(cell,rows+0x3C,4);
    out.pos.x+=32.f*cell[0];out.pos.y+=32.f*cell[1];
    return goodRig(out,nearTo);
}
// Script fiber only. Two independent routes to the aircraft. Runners such as VODKA patch
// the start of the handle lookup, so its body is checked rather than its first bytes.
const char* craftRoute="none";
bool codeAt(uintptr_t at,const BYTE* want,size_t n){
    BYTE code[32];return n<=sizeof code&&peek(at,code,n)&&!memcmp(code,want,n);
}
uintptr_t craftFromHandle(uint64_t low,uint64_t high){
    static auto base=titleBase();
    static const BYTE body[]={0xba,0x14,0x96,0x38,0xb1,0x48,0x89,0xf1,0xff,0x50,0x08,0x84,0xc0};
    if(!base||!low||!codeAt(base+0x350185,body,sizeof body))return 0;
    alignas(16) uint64_t handle[2]={low,high};
    return ((uintptr_t(*)(const uint64_t*))(base+0x350170))(handle);
}
uintptr_t craftFromPlayer(){
    static auto base=titleBase();
    static const BYTE entry[]={0x48,0x83,0xEC,0x28,0xE8,0x27,0x00,0x00,0x00,0x48,0x85,0xC0};
    uintptr_t ped=0;unsigned id=0;
    if(!base||!codeAt(base+0x4DD7510,entry,sizeof entry))return 0;
    if(!peek(base+0xAB56E38,&ped,8)||!peek(ped+0x9C,&id,4)||!id)return 0;
    return ((uintptr_t(*)(unsigned))(base+0x4DD7510))(id);
}
uintptr_t findCraft(uint64_t low,uint64_t high,const Vec4& nearTo){
    Rig g;
    uintptr_t at=craftFromHandle(low,high);
    if(readRig(at,nearTo,g)){craftRoute="handle";return at;}
    at=craftFromPlayer();
    if(readRig(at,nearTo,g)){craftRoute="player";return at;}
    craftRoute="none";return 0;
}
// A camera position is metres inside a 32 m tile, with the tile (two shorts) in w.
// Reading it keeps far cameras right; rounding is wrong beyond 16 m. Rounding stays
// as the fallback when w does not describe a place near the subject.
Vec4 tileLocal(Vec4 world,const Vec4& frame){
    short t[2];memcpy(t,&frame.w,4);
    float x=world.x-32.f*t[0],y=world.y-32.f*t[1];
    if(fabsf(x-frame.x)<400.f&&fabsf(y-frame.y)<400.f){world.x=x;world.y=y;return world;}
    return localPivot(world,frame);
}
void sendSample(DroneSample v){
    AcquireSRWLockExclusive(&sampleLock); droneSample=v; ReleaseSRWLockExclusive(&sampleLock);
}
DroneSample receiveSample(){
    AcquireSRWLockShared(&sampleLock);auto v=droneSample;ReleaseSRWLockShared(&sampleLock);return v;
}
float bumperYaw(WORD buttons,float stick){
    int left=(buttons&XINPUT_GAMEPAD_LEFT_SHOULDER)!=0;
    int right=(buttons&XINPUT_GAMEPAD_RIGHT_SHOULDER)!=0;
    return left||right ? .62f*(right-left) : stick;
}
// R3 alone switches LB and RB between turning and tilting the horizon, both together straighten it.
// With D-pad Down R3 starts and ends the drone, so that press does not count, nor one still held from it.
struct Bumpers {
    bool tilts=false,last=true;ULONGLONG noteUntil=0;
    static constexpr WORD both=XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER;
    void begin(){tilts=false;last=true;noteUntil=0;}
    void step(WORD b,ULONGLONG now){
        const bool r3=(b&XINPUT_GAMEPAD_RIGHT_THUMB)!=0;
        if(r3&&!last&&!(b&XINPUT_GAMEPAD_DPAD_DOWN)){tilts=!tilts;noteUntil=now+2500;logf("LB / RB: %s",tilts?"roll":"turn");}
        last=r3;
    }
    WORD turning(WORD b)const{return tilts?WORD(b&~both):b;}
    float bank(WORD b)const{return !tilts||(b&both)==both?0.f:(b&XINPUT_GAMEPAD_RIGHT_SHOULDER?-1.f:b&XINPUT_GAMEPAD_LEFT_SHOULDER?1.f:0.f);}
    static bool level(WORD b){return (b&both)==both;}
};
std::atomic<ULONGLONG> bumperNote{0};std::atomic<bool> bumperTilts{false};    // for the screen
void showBumpers(const Bumpers& b){bumperTilts=b.tilts;bumperNote=b.noteUntil;}
struct DroneChord {
    bool lastX=false,lastB=false,lastA=false;
    int edge(bool menu,bool x,bool b,bool active,bool a=false,bool locked=false){
        int action=menu&&x&&!lastX ? (active?-1:1) : 0;          // the start button also ends it
        if(!action&&active&&menu&&a&&!lastA)action=2;             // lock or unlock
        if(!action&&active&&locked&&menu&&b&&!lastB)action=3;     // follow on or off
        lastX=x;lastB=b;lastA=a;return action;
    }
    // Buttons already down when the scripts come back closed the map; they are not for the camera.
    void absorb(){lastX=lastB=lastA=true;}
};
float axis(SHORT v){
    float n=fminf(1.f,fabsf(v/32767.f));
    float a=fmaxf(0.f,(n-.18f)/.82f);
    return copysignf(a*(.35f+.65f*a),float(v));
}
constexpr unsigned actionId(const char* name){
    unsigned h=0;while(*name){h+=unsigned(*name++);h+=h<<10;h^=h>>6;}
    h+=h<<3;h^=h>>11;return h+(h<<15);
}
template<typename... Args> uint64_t* invokeDrone(uint64_t hash,Args... args){
    vhInit(hash);(vhPush(uint64_t(args)),...);return vhCall();
}
template<typename... Args> bool flagDrone(uint64_t hash,Args... args){
    auto r=invokeDrone(hash,args...);return r&&(r[0]&255)!=0;
}
void disableAction(unsigned id){invokeDrone(0xF863094301664992ull,0,id,1);}
// While D-pad Down is held the start button is the camera's, not the game's.
void reserveStartButton(WORD button,bool flying){
    if(button==XINPUT_GAMEPAD_X||flying)
        for(unsigned id:{actionId("input_jump"),actionId("input_next_camera"),
                         actionId("input_cinematic_cam"),actionId("input_cinematic_cam_hold")})disableAction(id);
    if(button==XINPUT_GAMEPAD_Y)
        for(unsigned id:{actionId("input_enter"),actionId("input_veh_exit")})disableAction(id);
    if(button==XINPUT_GAMEPAD_RIGHT_THUMB)
        for(unsigned id:{actionId("input_look_behind"),actionId("input_veh_look_behind")})disableAction(id);
}
void reserveFlightControls(){
    static constexpr unsigned ids[]={
#define AX(n) actionId("input_" #n)
        AX(move_lr),AX(move_ud),AX(look_lr),AX(look_ud),AX(aim),AX(attack),AX(attack2),
        AX(jump),AX(reload),AX(cover),AX(melee_attack),AX(weapon_wheel),AX(select_weapon),
        AX(veh_move_lr),AX(veh_move_ud),AX(veh_car_move_lr),AX(veh_car_move_ud),
        AX(veh_look_lr),AX(veh_look_ud),AX(veh_accelerate),AX(veh_brake),
        AX(veh_car_accelerate),AX(veh_car_brake),AX(veh_boat_accelerate),AX(veh_boat_brake),
        AX(veh_aim),AX(veh_attack),AX(veh_car_aim),AX(veh_car_attack),AX(veh_handbrake),
        AX(veh_fly_yaw_left),AX(veh_fly_yaw_right),AX(veh_fly_pitch_ud),AX(veh_fly_roll_lr),
        AX(veh_fly_throttle_up),AX(veh_fly_throttle_down),AX(veh_fly_attack),AX(veh_attack2),
        AX(veh_car_attack2),AX(veh_car_handbrake),AX(veh_car_select_next_weapon),
        AX(veh_select_next_weapon),AX(veh_boat_attack),AX(veh_boat_aim),
        AX(look_behind),AX(veh_look_behind),
        // Opening the parachute stays possible, everything else about it waits.
        AX(parachute_turn_lr),AX(parachute_turn_left_only),AX(parachute_turn_right_only),
        AX(parachute_pitch_ud),AX(parachute_pitch_up_only),AX(parachute_pitch_down_only),
        AX(parachute_brake_left),AX(parachute_brake_right),AX(parachute_precision_landing),
        AX(parachute_detach),AX(parachute_smoke)
#undef AX
    };
    for(unsigned id:ids)disableAction(id);
}
// The game's 1.0.2.1 stack lookup (28E0010) traverses this list.
// Snapshot IDs only. Do not change its nodes or stop all post-processing.
struct Effects {
    unsigned ids[32]{};unsigned count=0;
    bool has(unsigned id)const{for(unsigned i=0;i<count;i++)if(ids[i]==id)return true;return false;}
    bool read(){
        static auto base=titleBase();
        if(!base)return false;
        {
            static const BYTE sig[]={0x56,0x48,0x83,0xec,0x20,0x89,0xce,0xe8,0x14,0x0c,0x8a,0x02,0x48,0x8d,0x15,0xdd,0x60,0x29,0x08};
            BYTE code[sizeof sig];
            if(!peek(base+0x28e0010,code,sizeof code)||memcmp(code,sig,sizeof sig))return false;
            uintptr_t root=base+0xab76268,node=0;
            if(!peek(root,&node,8))return false;
            while(node!=root+8){
                if(!node||count==32)return false;
                uintptr_t slot=0,desc=0;unsigned id=0;
                if(!peek(node,&slot,8)||!peek(slot,&desc,8)||!peek(desc,&id,4)||!peek(node+0x108,&node,8))return false;
                ids[count++]=id;
            }
            return true;
        }
    }
};
struct Clarity {
    bool active=false,tc=false,valid=false;
    unsigned navFx=0,candidate=0;
    ULONGLONG at=0,seen=0;
    Effects baseline;
    void step(bool menu,bool clear,ULONGLONG now){
        if(clear!=active){
            active=clear;
            constexpr unsigned motion=actionId("postfx_motionblurlength");
            if(active)tc=flagDrone(0x5649534554435631ull,motion,0);
            else if(tc){invokeDrone(0x5649534554435630ull,motion);tc=false;}
        }
        if(clear)invokeDrone(0xE43A0FAFD2A6321Aull,0);
        if(!menu){
            if(navFx && flagDrone(0x651F95D81107C58Aull,navFx))
                invokeDrone(0xA4D48DB9354B22D2ull,navFx,0x3f800000u);
            navFx=candidate=0;at=0;return;
        }
        if(!at){at=now;baseline={};valid=baseline.read();logf("Quick Nav: stack=%d baseline=%u motion=%d",valid,baseline.count,tc);return;}
        // Only attenuate a single new, sustained effect in the menu-opening window.
        if(valid&&!navFx&&now-at>=110&&now-at<900){
            Effects cur{};unsigned next=0,added=0;
            if(cur.read())for(unsigned i=0;i<cur.count;i++)if(!baseline.has(cur.ids[i])){next=cur.ids[i];added++;}
            if(added!=1)candidate=0;
            else if(candidate!=next){candidate=next;seen=now;}
            else if(now-seen>=75&&flagDrone(0x651F95D81107C58Aull,next)){
                navFx=next;logf("Quick Nav: temporary effect %08X",next);
            }
        }
        if(navFx)invokeDrone(0xA4D48DB9354B22D2ull,navFx,0);
    }
};
struct FlightSession {
    bool flying=false,vehicle=false,ownCam=false,ownDrive=false,enteredCinema=false;
    unsigned id=0;
    uint64_t player=0;
    ULONGLONG start=0,nextReport=0;
    bool locked=false,manual=false,neutral=false,fixed=false;
    ULONGLONG changedAt=0;
    bool autoOn=false;       // the game's Auto Drive was running at the last script tick
    ULONGLONG autoOffAt=0;
    void releaseDrive(){
        if(ownDrive){
            invokeDrone(0x54A7A9BEF9C3D1B2ull,2,0);
            invokeDrone(0xCC6B9B7C4603EBF7ull);
        }
        if(ownCam){
            // Setting the cinematic camera to "off" makes the game ignore its cinematic button until the
            // next start: missions use that to block it. This hands the choice back to the player.
            invokeDrone(0x2FD87D99797956E1ull,0);
            invokeDrone(0x3D071693B6654C41ull,0);
            if(enteredCinema)invokeDrone(0x2C3F3E766539A5C9ull);
        }
        ownDrive=ownCam=enteredCinema=false;
    }
    void setLock(bool value,ULONGLONG now){
        locked=value;changedAt=now;neutral=false;
        if(!locked){manual=false;start=now;}
        logf("Follow Drone lock=%d",locked);
    }
    // The game sets its Auto Drive speed with LT and RT, so pedals only take over once it is off.
    bool pedalsSetSpeed(ULONGLONG now)const{return autoOn||(ownDrive&&now-start<4200);}
    void takeover(bool steer,bool pedals,ULONGLONG now){
        if(!locked||manual)return;
        const bool input=steer||(pedals&&!pedalsSetSpeed(now));
        if(!input)neutral=true;
        if(!neutral||!input)return;
        releaseDrive();manual=true;changedAt=now;
        autoOn=false;autoOffAt=0;
        logf("Follow Drone manual control, framing locked");
    }
    // Auto Drive ended while locked (B held, arrival, blocked route): hand the car back.
    void watchAuto(bool driving,ULONGLONG now){
        if(driving){autoOn=true;autoOffAt=0;return;}
        if(!autoOn)return;
        if(!autoOffAt)autoOffAt=now;
        if(now-autoOffAt<400)return;
        autoOn=false;autoOffAt=0;
        if(!locked||manual)return;
        releaseDrive();manual=true;changedAt=now;
        logf("Follow Drone: Auto Drive ended, manual control, framing locked");
    }
    void finish(){
        releaseDrive();autoOn=false;autoOffAt=0;
        flying=locked=manual=neutral=fixed=false;
        framingUntil.store(0);
        logf("Follow Drone exit");
    }
    void drive(DroneSample& v){
        if(manual||v.air)return;
        bool cinematic=flagDrone(0xCE552407408387F8ull);
        v.driving=flagDrone(0xBD224F14ACBC17C1ull);
        watchAuto(v.driving,v.stamp);
        if(manual)return;
        if(!ownCam&&!cinematic&&!v.driving&&!locked){
            invokeDrone(0x3D071693B6654C41ull,1);
            invokeDrone(0xD505EC79F6B13A40ull,1,0);
            ownCam=true;
        }
        if(ownCam&&cinematic)enteredCinema=true;
        bool allowed=flagDrone(0xEC17F3A2877D9F8Full);
        // Match script 000007's moving vehicle Auto Drive request.
        if(allowed&&!v.driving&&!ownDrive&&v.stamp-start<4200){
            auto r=invokeDrone(0x5ACC207E04945AEFull,player,playerHi);
            float speed=0;if(r)memcpy(&speed,r,4);
            if(speed>2.f){
                invokeDrone(0x6BE770A989A03770ull);
                invokeDrone(0x54A7A9BEF9C3D1B2ull,2,1);ownDrive=true;
            }
        }
        if(v.stamp>=nextReport){
            logf("Follow Drone cinematic=%d allowed=%d requested=%d autoDrive=%d",cinematic,allowed,ownDrive,v.driving);
            nextReport=v.stamp+1500;
        }
    }
    uint64_t playerHi=0;
};
// Any press, or a stick or trigger clearly off centre. Small drift on an idle pad does not count.
bool padInUse(const XINPUT_GAMEPAD& p){
    auto away=[](SHORT v){return v>9000||v<-9000;};
    return p.wButtons||p.bLeftTrigger>40||p.bRightTrigger>40||away(p.sThumbLX)||away(p.sThumbLY)||away(p.sThumbRX)||away(p.sThumbRY);
}
// Several pads can be connected. Follow the one in use and stay on it until it is idle and another is touched.
// Slots 0-3 are XInput, 4 is a pad the runner reads through SDL, 5 is what the game itself sees.
constexpr int kPads=6;
struct PadPicker {
    int slot=-1;
    int pick(const bool (&on)[kPads],const XINPUT_GAMEPAD (&pads)[kPads]){
        if(slot>=0&&(!on[slot]))slot=-1;
        if(slot>=0&&padInUse(pads[slot]))return slot;
        for(int i=0;i<kPads;i++)if(on[i]&&i!=slot&&padInUse(pads[i]))return slot=i;
        if(slot<0)for(int i=0;i<kPads;i++)if(on[i])return slot=i;
        return slot;
    }
};
XINPUT_GAMEPAD fromSdl(const SHORT (&axes)[6],unsigned buttons){
    XINPUT_GAMEPAD p{};
    auto flip=[](SHORT v){return SHORT(v==-32768?32767:-v);};
    p.sThumbLX=axes[0];p.sThumbLY=flip(axes[1]);p.sThumbRX=axes[2];p.sThumbRY=flip(axes[3]);
    p.bLeftTrigger=BYTE(axes[4]>0?axes[4]>>7:0);p.bRightTrigger=BYTE(axes[5]>0?axes[5]>>7:0);
    static const WORD map[15]={XINPUT_GAMEPAD_A,XINPUT_GAMEPAD_B,XINPUT_GAMEPAD_X,XINPUT_GAMEPAD_Y,XINPUT_GAMEPAD_BACK,0,
        XINPUT_GAMEPAD_START,XINPUT_GAMEPAD_LEFT_THUMB,XINPUT_GAMEPAD_RIGHT_THUMB,XINPUT_GAMEPAD_LEFT_SHOULDER,
        XINPUT_GAMEPAD_RIGHT_SHOULDER,XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_RIGHT};
    for(int i=0;i<15;i++)if(buttons>>i&1)p.wButtons|=map[i];
    return p;
}
// PlayStation and other pads never show up in XInput. When the runner has them open in SDL 3,
// read them there. Nothing is opened or changed.
struct SdlPad {
    using WasInit=unsigned(*)(unsigned);using List=unsigned*(*)(int*);using Free=void(*)(void*);
    using FromId=void*(*)(unsigned);using Axis=SHORT(*)(void*,int);using Button=bool(*)(void*,int);
    WasInit wasInit=nullptr;List list=nullptr;Free release=nullptr;FromId fromId=nullptr;Axis axisOf=nullptr;Button button=nullptr;
    unsigned ids[8]{};int count=0;ULONGLONG next=0;bool ready=false;
    bool read(XINPUT_GAMEPAD& out,ULONGLONG now){
        if(now>=next){
            next=now+1000;count=0;
            if(!ready){
                HMODULE m=GetModuleHandleW(L"SDL3.dll");if(!m)return false;
                auto get=[&](auto& f,const char* n){FARPROC p=GetProcAddress(m,n);memcpy(&f,&p,sizeof f);return p!=nullptr;};
                ready=get(wasInit,"SDL_WasInit")&&get(list,"SDL_GetGamepads")&&get(release,"SDL_free")&&
                      get(fromId,"SDL_GetGamepadFromID")&&get(axisOf,"SDL_GetGamepadAxis")&&get(button,"SDL_GetGamepadButton");
                if(!ready)return false;
            }
            if(!(wasInit(0x2000)&0x2000))return false;      // SDL_INIT_GAMEPAD
            int n=0;if(unsigned* found=list(&n)){for(int i=0;i<n&&i<8;i++)ids[count++]=found[i];release(found);}
        }
        bool any=false;
        for(int k=0;k<count;k++){
            void* g=fromId(ids[k]);if(!g)continue;
            SHORT a[6];unsigned b=0;
            for(int i=0;i<6;i++)a[i]=axisOf(g,i);
            for(int i=0;i<15;i++)if(button(g,i))b|=1u<<i;
            auto p=fromSdl(a,b);
            if(!any||padInUse(p))out=p;
            any=true;
            if(padInUse(p))break;
        }
        return any;
    }
};
// The buttons and sticks as the game's own actions, for a pad only the runner can see.
struct GameButton { WORD button; unsigned ids[5]; };
const GameButton kGameButtons[]={
    {XINPUT_GAMEPAD_DPAD_UP,{0x911CB09E,0x0DC15ADD,0x6319DB71}},{XINPUT_GAMEPAD_DPAD_DOWN,{0x4403F97F,0xB1DA5574,0x05CA7C52}},
    {XINPUT_GAMEPAD_DPAD_LEFT,{0xAD7FCC5B,0x1AF81D9E,0xA65EBAB4}},{XINPUT_GAMEPAD_DPAD_RIGHT,{0x65F9EC5B,0x82A9B758,0xDEB34313}},
    {XINPUT_GAMEPAD_A,{0x43DBF61F,0x37933367,0xC7B5340A,0x8FFC75D6}},{XINPUT_GAMEPAD_B,{0x308588E6,0x22A3B800,0x156F7119,0xE30CD707,0xB2F377E8}},
    {XINPUT_GAMEPAD_X,{0xFBD7B3E6,0xA4DB0458,0x6DB8C62F,0xD9D0E1C0}},{XINPUT_GAMEPAD_Y,{0xD596CFB0,0x771D6E13,0x7C0162C0,0xCEFD9220}},
    {XINPUT_GAMEPAD_LEFT_SHOULDER,{0xCBD5B26E,0xE624C062,0xE885EF16,0xAC4BD4F1,0x9469BE68}},
    {XINPUT_GAMEPAD_RIGHT_SHOULDER,{0x110AD1D2,0x91E9231C,0x17BEC168,0xDE794E3E}},
    {XINPUT_GAMEPAD_LEFT_THUMB,{0xDB096B85,0x43CDA5B0}},{XINPUT_GAMEPAD_RIGHT_THUMB,{0x9959A6F0,0x7DA48D2A}},
};
bool gameSeesPad(XINPUT_GAMEPAD& p){
    if(flagDrone(0xD81D48E75A8E2B98ull,0))return false;      // keyboard and mouse in use
    auto value=[](std::initializer_list<unsigned> ids){
        float best=0;
        for(unsigned id:ids)for(uint64_t fn:{0xACD84A9C13C36472ull,0x13ADF63AA47B2F63ull}){
            auto r=invokeDrone(fn,0,id);float v=0;if(r)memcpy(&v,r,4);
            if(std::isfinite(v)&&fabsf(v)>fabsf(best))best=fmaxf(-1.f,fminf(1.f,v));
        }
        return best;
    };
    p={};
    p.sThumbLX=SHORT(32767*value({0x1F8EEF84,0xFB56DD5B,0x4D8FB4C1}));p.sThumbLY=SHORT(-32767*value({0x5418D8AB,0x091178D0,0xFDA83190}));
    p.sThumbRX=SHORT(32767*value({0xA6B769E9,0x3D23549A,0xA987235F}));p.sThumbRY=SHORT(-32767*value({0x27A5EBC0,0xEB4130DF,0xD2047988}));
    p.bLeftTrigger=BYTE(255*fmaxf(0.f,value({0xF84FA74F,0x26E9DC00,0x2B314A1E})));p.bRightTrigger=BYTE(255*fmaxf(0.f,value({0x07CE1E61,0x8CC9CD42,0x26E9CD17})));
    for(auto& b:kGameButtons)for(unsigned id:b.ids)if(id&&flagDrone(0x6A8DA5B50C5DE432ull,0,id)){p.wButtons|=b.button;break;}
    return true;
}
XINPUT_GAMEPAD flightPad(ULONGLONG now){
    static ULONGLONG retry[4]{};
    static PadPicker picker;
    static SdlPad sdl;
    static int shown=-1;
    bool on[kPads]{};XINPUT_GAMEPAD pads[kPads]{};
    for(unsigned i=0;i<4;i++){
        if(now<retry[i])continue;
        XINPUT_STATE s{};
        if(XInputGetState(i,&s)==ERROR_SUCCESS){on[i]=true;pads[i]=s.Gamepad;}
        else retry[i]=now+2000;
    }
    on[4]=sdl.read(pads[4],now);
    if(!on[0]&&!on[1]&&!on[2]&&!on[3]&&!on[4])on[5]=gameSeesPad(pads[5]);
    const int k=picker.pick(on,pads);
    if(k!=shown){
        shown=k;
        if(k<0)logf("controller: none");
        else if(k==4)logf("controller: read through SDL");
        else if(k==5)logf("controller: read through the game's own actions");
        else logf("controller: using %d of %d%d%d%d",k+1,on[0],on[1],on[2],on[3]);
    }
    return k<0?XINPUT_GAMEPAD{}:pads[k];
}
// Freecam (F3): nothing the camera uses may reach the character. D-pad Down stays, it opens Follow Drone.
void reserveFreecamControls(){
    for(auto& b:kGameButtons)if(b.button!=XINPUT_GAMEPAD_DPAD_DOWN)for(unsigned id:b.ids)if(id)disableAction(id);
    for(unsigned id:{actionId("input_sprint"),actionId("input_duck"),actionId("input_enter"),actionId("input_veh_exit"),
                     actionId("input_context"),actionId("input_select_next_weapon"),actionId("input_select_prev_weapon"),
                     actionId("input_next_weapon"),actionId("input_prev_weapon"),actionId("input_weapon_wheel_next"),
                     actionId("input_weapon_wheel_prev"),actionId("input_toggle_holster"),actionId("input_quick_equip_item"),
                     0xB238FE0Bu,0x6070D032u,0xCE303F91u,0xD0842EDFu,0xF78D7337u,0xFD0F0C2Cu,0xCC1075A7u,0xC70843F0u,0x8601EC91u})disableAction(id);
}
SRWLOCK manualLock=SRWLOCK_INIT;
XINPUT_GAMEPAD manualState{};
XINPUT_GAMEPAD manualAxes(){
    AcquireSRWLockShared(&manualLock);auto p=manualState;ReleaseSRWLockShared(&manualLock);return p;
}
void droneTick(){
    static FlightSession session;
    static DroneChord keys;
    static Clarity clarity;
    static ULONGLONG menuAt=0;
    static LONGLONG heldAt=0,pressedAt=0;static Vec4 heldTarget{},pressedTarget{};static bool heldPlace=false;
    LARGE_INTEGER counts;QueryPerformanceCounter(&counts);
    DroneSample v{};auto now=v.stamp=GetTickCount64();
    bool focus=gameFocused();
    auto pad=controllerActive(focus)?flightPad(now):XINPUT_GAMEPAD{};
    auto btn=[&](WORD mask){return (pad.wButtons&mask)!=0;};
    if(session.flying)exitChordUntil.store(now+400);
    static Bumpers bumpers;
    AcquireSRWLockExclusive(&manualLock);manualState=pad;ReleaseSRWLockExclusive(&manualLock);
    if(manualPad.load() && now<padUntil.load()){reserveFlightControls();reserveFreecamControls();}
    bool menu=btn(XINPUT_GAMEPAD_DPAD_DOWN)||(focus&&down(VK_DOWN));
    const WORD start=startButton.load();
    bool x=btn(start)||(focus&&(down('X')||down(VK_SPACE)));
    bool lockButton=btn(XINPUT_GAMEPAD_A)||(focus&&down('A'));
    static bool escape=false;
    const bool resumed=scriptStalled(now);lastTick.store(now);
    if(resumed)keys.absorb();
    int event=keys.edge(menu,x,btn(XINPUT_GAMEPAD_B),session.flying,lockButton,session.locked);
    const bool esc=focus&&down(VK_ESCAPE);
    if(session.flying&&esc&&!escape&&!resumed)event=-1;
    escape=esc;
    if(resumed&&session.flying)logf("Follow Drone resumed after the map or a menu, shot kept");
    if(!menu){menuAt=0;heldAt=0;}else if(!menuAt){menuAt=now;heldAt=counts.QuadPart;heldPlace=false;loadPromptPlace();}
    bool cancel=abortFlight.exchange(false)||otherCamera.load()||showerStart.load()!=0;
    static ULONGLONG settle=0;
    if(!menu&&!session.flying&&!clarity.active&&now>=settle)return;
    auto r=invokeDrone(0x6471F11FF69D8A77ull);
    uint64_t a=r?r[0]:0,b=r?r[1]:0;
    if(!a||flagDrone(0x18AFB44582A4E077ull,a,b))cancel=true;
    if(!cancel){
        auto pos=invokeDrone(0x6C660BB25792A0F9ull,a,b,0);
        if(pos)memcpy(&v.target,pos,12);
        if(!pos||!finite3(v.target)||dot3(v.target,v.target)<.01f)cancel=true;
    }
    if(!cancel&&heldAt&&!heldPlace){heldTarget=v.target;heldPlace=true;}
    if(!cancel&&(session.flying||event==1))v.car=flagDrone(0xE2DA35F466854298ull,a,b,0,0,1);
    if(session.flying&&session.vehicle!=v.car&&session.locked){
        session.releaseDrive();session.vehicle=v.car;session.manual=true;
    }
    if(session.flying&&(cancel||event<0||a!=session.player||session.vehicle!=v.car)){session.finish();settle=now+400;}
    else if(!cancel&&event==1){
        session.changedAt=session.start=session.nextReport=now;session.flying=true;session.vehicle=v.car;session.id++;
        session.player=a;session.playerHi=b;
        pressedAt=counts.QuadPart;pressedTarget=v.target;
        bumpers.begin();showBumpers(bumpers);
        logf("Follow Drone enter car=%d player=%.1f %.1f %.1f",v.car,v.target.x,v.target.y,v.target.z);
    }
    if(session.flying&&event==2)session.setLock(!session.locked,now);
    if(session.flying&&event==3){
        session.fixed=!session.fixed;session.changedAt=now;
        logf("Follow Drone follow=%d",!session.fixed);
    }
    v.active=session.flying;v.started=session.changedAt;v.id=session.id;v.locked=session.locked;v.fixed=session.fixed;
    v.heldAt=heldPlace?heldAt:0;v.heldTarget=heldTarget;v.pressedAt=pressedAt;v.pressedTarget=pressedTarget;
    v.menu=!cancel&&menu&&now-menuAt>=160;
    bool cinema=clarity.active&&!v.active&&!menu&&!cancel&&flagDrone(0xCE552407408387F8ull);
    clarity.step(menu&&!cancel,!cancel&&(menu||v.active||cinema),now);
    if(!cancel&&menu)reserveStartButton(start,session.flying);
    // Down + B turns follow on and off, so the game must not also act on that B.
    if(!cancel&&(v.active||now<settle)&&(menu||btn(XINPUT_GAMEPAD_B))){
        disableAction(actionId("input_veh_cin_cam"));disableAction(actionId("input_parachute_detach"));
    }
    if(v.active){
        uint64_t owner=a,hi=b;
        if(v.car){
            auto veh=invokeDrone(0xE5D157829F6B52FEull,a,b,0);
            if(veh&&veh[0]){
                owner=veh[0];hi=veh[1];
                auto model=invokeDrone(0x6DEF2C9A2589560Cull,owner,hi);
                uint64_t key=model?model[0]:0;
                v.air=key&&(flagDrone(0x6241EB3F464A92E9ull,key)||flagDrone(0x535078529427C5E3ull,key));
                if(v.air)v.craft=findCraft(owner,hi,v.target);
            }
        }
        Vec4 dir{};
        auto forward=invokeDrone(0xA44F6468DBED263Full,owner,hi);
        if(forward)memcpy(&dir,forward,12);
        v.headingValid=finite3(dir)&&hypotf(dir.x,dir.y)>.05f;
        if(v.headingValid)v.heading=atan2f(dir.y,dir.x);
        framingUntil.store(v.locked?0:now+400);
        if(!v.locked)reserveFlightControls();
        if(menu&&lockButton){
            disableAction(actionId("input_sprint"));disableAction(actionId("input_veh_handbrake"));
            disableAction(actionId("input_veh_car_handbrake"));
        }
        if(v.car&&!v.air){
            bool steer=abs(int(pad.sThumbLX))>8500||(focus&&!menu&&(down('A')||down('D')));
            bool pedals=pad.bLeftTrigger>40||pad.bRightTrigger>40||
                 (focus&&!menu&&(down('W')||down('S')||down(VK_LBUTTON)||down(VK_RBUTTON)));
            if(session.locked&&(sightInUse(now)||flagDrone(0x46F61F889670BA90ull)))pedals=false;   // LT aims
            session.takeover(steer,pedals,now);
            session.drive(v);
            // One line per press and one 3 s later, to show whether the game changed speed.
            static bool pressed=false;static ULONGLONG checkAt=0;
            const bool speedKey=session.locked&&!session.manual&&pedals;
            const bool edge=speedKey&&!pressed;pressed=speedKey;
            if(edge||(checkAt&&now>=checkAt)){
                auto sp=invokeDrone(0x5ACC207E04945AEFull,a,b);float ms=0;if(sp)memcpy(&ms,sp,4);
                logf("Auto Drive speed: %s, %.1f m/s, autoDrive=%d",edge?(pad.bLeftTrigger>40?"LT":"RT"):"3 s later",ms,v.driving);
                checkAt=edge?now+3000:0;
            }
            v.started=session.changedAt;
        }
        if(v.locked){v.aiming=flagDrone(0x46F61F889670BA90ull);sendSample(v);return;}
        v.strafe=axis(pad.sThumbLX);v.forward=axis(pad.sThumbLY);
        bumpers.step(pad.wButtons,now);showBumpers(bumpers);
        v.bank=bumpers.bank(pad.wButtons);v.level=Bumpers::level(pad.wButtons);
        v.pan=bumperYaw(bumpers.turning(pad.wButtons),axis(pad.sThumbRX));v.tilt=axis(pad.sThumbRY);
        v.lift=(int(pad.bRightTrigger)-int(pad.bLeftTrigger))/255.f;
        if(fabsf(v.lift)<.09f)v.lift=0;

        v.zoom=float(btn(XINPUT_GAMEPAD_DPAD_LEFT))-float(btn(XINPUT_GAMEPAD_DPAD_RIGHT));
        if(focus&&!menu){
            auto pair=[](const auto& plus,const auto& minus){return float(down(plus))-float(down(minus));};
            auto add=[](float& a,float b){a=fminf(1,fmaxf(-1,a+b));};
            add(v.forward,pair(g_keys.fwd,g_keys.back));add(v.strafe,pair(g_keys.right,g_keys.left));
            add(v.lift,pair(g_keys.up,g_keys.down));add(v.pan,pair('L','J'));add(v.tilt,pair('I','K'));
            add(v.zoom,pair(g_keys.zoomOut,g_keys.zoomIn));   // more is a wider view
            add(v.bank,pair(g_keys.rollRight,g_keys.rollLeft));v.level|=down(g_keys.reset);
        }
    }
    sendSample(v);
}
// The drone takes over the picture that was on screen when it was asked for. By the first frame after the press the
// game can already show another one: holding D-pad Down may swap the cinematic shot, and starting in a car turns the
// cinematic camera on. So the last frames are kept, and the one from before is handed over.
struct EntryView {
    struct Shot { CamFrame frame{};LONGLONG at=0; };
    Shot ring[32];unsigned next=0,count=0;
    Shot held;LONGLONG heldAt=0;bool have=false,cut=false;
    static Vec4 world(const CamFrame& f){short t[2];memcpy(t,&f.pos.w,4);return {f.pos.x+32.f*t[0],f.pos.y+32.f*t[1],f.pos.z,0};}
    static bool cutBetween(const CamFrame& a,const CamFrame& b){
        const Vec4 p=world(a),q=world(b),d{p.x-q.x,p.y-q.y,p.z-q.z,0};
        return dot3(d,d)>9.f||dot3(a.fwd,b.fwd)<.94f;      // 3 m or 20 degrees in one frame is another shot
    }
    const Shot* before(LONGLONG t)const{
        for(unsigned i=1;i<=count;i++){const Shot& s=ring[(next+32-i)%32];if(s.at<t)return &s;}
        return nullptr;
    }
    void see(const CamFrame& f,LONGLONG now,const DroneSample& v){
        const LONGLONG soon=g_freq.QuadPart/2;             // later than this the game changed shots by itself
        if(v.heldAt!=heldAt){
            heldAt=v.heldAt;have=cut=false;
            if(const Shot* s=heldAt?before(heldAt):nullptr){
                held=*s;have=true;
                // Frames that came in before the script told us.
                const Shot* last=s;
                for(unsigned i=count;i>=1;i--){const Shot& x=ring[(next+32-i)%32];if(x.at>last->at){cut|=cutBetween(last->frame,x.frame);last=&x;}}
            }
        }
        if(have&&!cut&&count&&now-heldAt<soon)cut=cutBetween(ring[(next+31)%32].frame,f);
        ring[next]={f,now};next=(next+1)%32;if(count<32)count++;
    }
    // Puts the picture from before into f, as far from the player as it was then.
    bool start(CamFrame& f,const DroneSample& v){
        if(!v.pressedAt)return false;
        const Shot* s=before(v.pressedAt);Vec4 from=v.pressedTarget;
        const bool swapped=have&&cut&&heldAt==v.heldAt;
        if(swapped){s=&held;from=v.heldTarget;}
        if(!s||!finite3(s->frame.pos)||!finite3(s->frame.fwd)||!finite3(from))return false;
        if(!swapped&&v.pressedAt-s->at>g_freq.QuadPart/4)return false;      // too old to be what was on screen
        const Vec4 p=world(s->frame),d{p.x-from.x,p.y-from.y,p.z-from.z,0};
        if(dot3(d,d)>300.f*300.f)return false;
        const Vec4 now=world(f);const Vec4 to{v.target.x+d.x,v.target.y+d.y,v.target.z+d.z,0},m{to.x-now.x,to.y-now.y,to.z-now.z,0};
        f.pos.x+=m.x;f.pos.y+=m.y;f.pos.z+=m.z;            // the tile stays this frame's own
        memcpy(&f.right,&s->frame.right,12);memcpy(&f.fwd,&s->frame.fwd,12);memcpy(&f.up,&s->frame.up,12);f.fov=s->frame.fov;
        logf("Follow Drone: starts from the view before %s, %.1f m from the game's new one",swapped?"D-pad Down":"the press",sqrtf(dot3(m,m)));
        return true;
    }
};
struct FlyingCamera {
    unsigned id=0;
    Vec4 offset{},velocity{};
    float yaw=0,pitch=0,signR=1,signU=1,turn=-1,fov=55,pan=0,tilt=0;
    float previousHeading=0;
    bool tracking=false;
    uintptr_t mount=0;       // aircraft the shot is bolted to, 0 = heading follow
    Vec4 seat{},look{},side{},top{};  // camera position and axes in the aircraft's own axes
    float roll=0;            // horizon tilt, eased to the one asked for
    float bank=0;            // tilt set with the bumpers or keys
    static Vec4 into(const Rig& g,const Vec4& v){return {dot3(v,g.right),dot3(v,g.fwd),dot3(v,g.up),0};}
    static Vec4 outOf(const Rig& g,const Vec4& v){
        return {v.x*g.right.x+v.y*g.fwd.x+v.z*g.up.x,v.x*g.right.y+v.y*g.fwd.y+v.z*g.up.y,
                v.x*g.right.z+v.y*g.fwd.z+v.z*g.up.z,0};
    }
    static void put(Vec4& row,const Vec4& v){row.x=v.x;row.y=v.y;row.z=v.z;}
    void view(CamFrame& f){
        basis(yaw,pitch,f.right,f.fwd,f.up,signR,signU);
        if(roll==0)return;
        float c=cosf(roll),s=sinf(roll);Vec4 r=f.right,u=f.up;
        put(f.right,{r.x*c+u.x*s,r.y*c+u.y*s,r.z*c+u.z*s,0});
        put(f.up,{u.x*c-r.x*s,u.y*c-r.y*s,u.z*c-r.z*s,0});
    }
    // What the view hangs from. The aircraft itself is read at camera time; the player
    // position comes from the script, a moment older and swayed by the seat.
    bool onCraft=false;
    Vec4 fromPlayer{};
    void hang(bool craft,const Vec4& player,const Vec4& body){
        if(craft==onCraft)return;
        if(craft){offset.x+=player.x-body.x;offset.y+=player.y-body.y;offset.z+=player.z-body.z;}
        else offset=fromPlayer;
        onCraft=craft;
    }
    // Once a second while locked: which mode is live and whether the airframe moved each frame.
    ULONGLONG noteAt=0;unsigned frames=0,still=0;Vec4 lastBody{};float reach=0;
    void note(const DroneSample& v,bool rigid,const Rig& g){
        if(!v.air)return;
        const auto now=GetTickCount64();
        ++frames;
        if(rigid){
            Vec4 d{g.pos.x-lastBody.x,g.pos.y-lastBody.y,g.pos.z-lastBody.z,0};
            float step=sqrtf(dot3(d,d));if(step<1e-4f)++still;
            if(step<50)reach+=step;
            lastBody=g.pos;
        }
        if(now<noteAt)return;
        if(noteAt)logf("lock: %s via %s, %u frames, %u without movement, travelled %.2f m, nose %.1f bank %.1f deg, script lag %.2f m",
            rigid?"AIRFRAME":"HEADING ONLY",craftRoute,frames,still,reach,
            rigid?asinf(fmaxf(-1.f,fminf(1.f,g.fwd.z)))*57.29578f:0.f,rigid?asinf(fmaxf(-1.f,fminf(1.f,g.right.z)))*57.29578f:0.f,
            rigid?sqrtf((g.pos.x-v.target.x)*(g.pos.x-v.target.x)+(g.pos.y-v.target.y)*(g.pos.y-v.target.y)+(g.pos.z-v.target.z)*(g.pos.z-v.target.z)):0.f);
        noteAt=now+1000;frames=still=0;reach=0;
    }
    // Full pitch, bank, heading and position of the aircraft drive the camera.
    bool bolted(CamFrame& f,const DroneSample& v,const Vec4& anchor,bool have,const Rig& g){
        note(v,have,g);
        if(!have){mount=0;return false;}
        const Vec4 body=anchor;
        if(mount!=v.craft){
            mount=v.craft;view(f);
            seat=into(g,{anchor.x+offset.x-body.x,anchor.y+offset.y-body.y,anchor.z+offset.z-body.z,0});
            side=into(g,f.right);look=into(g,f.fwd);top=into(g,f.up);
        }
        const Vec4 at=outOf(g,seat);
        put(f.right,outOf(g,side));put(f.fwd,outOf(g,look));put(f.up,outOf(g,top));
        f.pos.x=body.x+at.x;f.pos.y=body.y+at.y;f.pos.z=body.z+at.z;f.fov=fov;
        // Keep the free-flight state current so unlocking continues from this view.
        offset={f.pos.x-anchor.x,f.pos.y-anchor.y,f.pos.z-anchor.z,0};
        yaw=atan2f(f.fwd.y,f.fwd.x);pitch=asinf(fminf(.999f,fmaxf(-.999f,f.fwd.z)));
        Vec4 r{},fw{},u{};basis(yaw,pitch,r,fw,u,signR,signU);
        roll=atan2f(dot3(f.right,u),dot3(f.right,r));
        return true;
    }
    // Follow off: the shot hangs from a fixed place in the world, wherever the player goes.
    bool fixed=false;
    Vec4 place{},shown{};    // that place, and where the last picture was taken, in world metres
    void step(CamFrame& f,const DroneSample& v,float dt){
        Rig g;const bool have=v.craft&&readRig(v.craft,v.target,g);
        const Vec4 player=tileLocal(v.target,f.pos),body=have?tileLocal(g.pos,f.pos):player;
        if(id!=v.id)fixed=false;
        if(v.fixed&&id==v.id){
            if(!fixed){fixed=true;place=shown;offset=velocity={};mount=0;tracking=false;}
            // Measured from the player, so the 32 m tiles never matter, however far away he is.
            const Vec4 spot{player.x+(place.x-v.target.x),player.y+(place.y-v.target.y),player.z+(place.z-v.target.z),0};
            DroneSample still=v;still.craft=0;still.air=still.headingValid=false;
            move(f,still,dt,spot,false,g);
        }else{
            if(fixed){       // from here on it follows again, starting with the view as it is
                fixed=false;onCraft=have;velocity={};mount=0;tracking=false;
                const Vec4 from=have?g.pos:v.target;
                offset={shown.x-from.x,shown.y-from.y,shown.z-from.z,0};
            }
            if(id==v.id)hang(have,player,body);
            move(f,v,dt,have?body:player,have,g);
        }
        fromPlayer={f.pos.x-player.x,f.pos.y-player.y,f.pos.z-player.z,0};
        shown={v.target.x+fromPlayer.x,v.target.y+fromPlayer.y,v.target.z+fromPlayer.z,0};
    }
    void settle(float dt){
        float off=remainderf(roll-bank,6.2831853f)*expf(-6*dt);
        if(fabsf(off)<.0005f)off=0;
        roll=bank+off;
    }
    void move(CamFrame& f,const DroneSample& v,float dt,const Vec4& anchor,bool have,const Rig& g){
        if(id!=v.id){
            id=v.id;velocity={};pan=tilt=roll=bank=0;tracking=false;mount=0;
            yaw=atan2f(f.fwd.y,f.fwd.x);pitch=asinf(fminf(.999f,fmaxf(-.999f,f.fwd.z)));
            signR=f.fwd.y*f.right.x-f.fwd.x*f.right.y<0?-1.f:1.f;
            signU=f.up.z<0?-1.f:1.f;turn=-signR;
            offset={f.pos.x-anchor.x,f.pos.y-anchor.y,f.pos.z-anchor.z,0};
            onCraft=have;noteAt=0;
            // Start exactly where the game camera is. Only reject nonsense.
            if(!finite3(offset)||dot3(offset,offset)>300.f*300.f)
                offset={-5*f.fwd.x,-5*f.fwd.y,2,0};
            logf("Follow Drone start: camera %.1f m away, %s",sqrtf(dot3(offset,offset)),have?"on the aircraft":"on the player");
            fov=std::isfinite(f.fov)?fmaxf(3,fminf(f.fov,120)):55;       // long lenses of the cinematic camera too
            Vec4 r{},fw{},u{};basis(yaw,pitch,r,fw,u,signR,signU);       // and its tilt, which then levels out
            roll=atan2f(dot3(f.right,u),dot3(f.right,r));if(fabsf(roll)<.002f)roll=0;
        }
        // Cars and characters: rotate the boom and the lens by the same heading delta.
        // Aircraft are bolted to the airframe, with this as the fallback.
        if(v.locked){
            velocity={};pan=tilt=0;
            if(bolted(f,v,anchor,have,g)){tracking=false;return;}
            if(!v.fixed)settle(dt);
            if(tracking&&v.headingValid){
                float delta=remainderf(v.heading-previousHeading,6.2831853f);
                float c=cosf(delta),sn=sinf(delta);
                float x=offset.x*c-offset.y*sn;
                offset.y=offset.x*sn+offset.y*c;offset.x=x;
                yaw=remainderf(yaw+delta,6.2831853f);
            }
            tracking=v.headingValid;previousHeading=v.heading;
            view(f);
            f.pos.x=anchor.x+offset.x;f.pos.y=anchor.y+offset.y;f.pos.z=anchor.z+offset.z;
            f.fov=fov;
            return;
        }
        tracking=false;mount=0;
        if(v.level)bank=0;
        else if(v.bank!=0){const float by=v.bank*g_rollRate*.017453293f*dt;bank=remainderf(bank+by,6.2831853f);roll=remainderf(roll+by,6.2831853f);}
        settle(dt);
        float k=1-expf(-14*dt);
        pan+=(v.pan-pan)*k;tilt+=(v.tilt-tilt)*k;
        yaw=remainderf(yaw+turn*pan*dt*2.5f,6.2831853f);
        pitch=fminf(1.562f,fmaxf(-1.562f,pitch+tilt*dt*1.75f*(g_invertMouseY?-1:1)));
        view(f);
        float rate=g_speed*v.speed/fmaxf(1,sqrtf(v.strafe*v.strafe+v.forward*v.forward+v.lift*v.lift));
        auto ease=[&](float& pos,float& speed,float desired){
            speed+=(rate*desired-speed)*(1-expf(-dt*(fabsf(desired)>.01f?g_accel:g_damping)));
            pos+=speed*dt;
        };
        ease(offset.x,velocity.x,v.forward*f.fwd.x+v.strafe*f.right.x);
        ease(offset.y,velocity.y,v.forward*f.fwd.y+v.strafe*f.right.y);
        ease(offset.z,velocity.z,v.forward*f.fwd.z+v.lift);
        f.pos.x=anchor.x+offset.x;f.pos.y=anchor.y+offset.y;f.pos.z=anchor.z+offset.z;
        f.fov=fov=fmaxf(fminf(12,fov),fminf(fmaxf(110,fov),fov+v.zoom*dt*40));
    }
};
bool droneFrame(CamFrame* f,float dt,ULONGLONG now,bool shower,bool focus,LONGLONG counts=0){
    static EntryView entryView;
    static FlyingCamera flight;
    static ULONGLONG exitAt=0;
    static CamFrame last;
    static Vec4 exitOffset;
    static Vec4 stalledAt;static bool stalled=false;
    auto v=receiveSample();
    otherCamera.store(g_on||shower);
    if(shower||g_on){flight.id=0;exitAt=0;return false;}
    if(!counts){LARGE_INTEGER q;QueryPerformanceCounter(&q);counts=q.QuadPart;}
    if(!flight.id||flight.id!=v.id)entryView.see(*f,counts,v);
    if(v.active&&(now<=v.stamp||now-v.stamp<400)){
        padUntil.store(v.locked?0:now+400);
        if(focus&&down(g_keys.toggle))abortFlight=true;
        exitAt=0;stalled=false;
        static StepAside aside;
        if(aside.step(v.locked&&flight.id==v.id,v.aiming||sightInUse(now),now)){last=*f;return true;}
        if(flight.id!=v.id)entryView.start(*f,v);
        flight.step(*f,v,dt);last=*f;
        return true;
    }
    padUntil.store(0);
    // The script is only stalled, by the map, a menu or minimising: keep the shot for when it is
    // back. While the world stands still show it too, so closing the map does not flash the game
    // camera. If the game camera moves, the world is running without us and gets its view back.
    if(v.active&&flight.id){
        short t[2];memcpy(t,&f->pos.w,4);
        const Vec4 at{f->pos.x+32.f*t[0],f->pos.y+32.f*t[1],f->pos.z,0};
        if(!stalled){stalled=true;stalledAt=at;}
        const Vec4 d{at.x-stalledAt.x,at.y-stalledAt.y,at.z-stalledAt.z,0};
        if(dot3(d,d)>.25f)return false;
        flight.step(*f,v,0);
        return true;
    }
    stalled=false;
    if(flight.id){
        flight.id=0;exitAt=now;exitOffset=flight.fromPlayer;
        if(dot3(exitOffset,exitOffset)>60.f*60.f)exitAt=0;     // left far behind: a cut, not a dash across town
    }
    if(exitAt&&now-exitAt<350&&finite3(v.target)&&dot3(v.target,v.target)>.01f){
        CamFrame dest=*f;
        auto anchor=tileLocal(v.target,f->pos);
        last.pos.x=anchor.x+exitOffset.x;last.pos.y=anchor.y+exitOffset.y;last.pos.z=anchor.z+exitOffset.z;
        blendShot(f,last,dest,anchor,smoothWeight(float(now-exitAt)/350.f));
        return true;
    }
    exitAt=0;return false;
}
void VISE_CALL droneHud(void*,const vise_draw_api_v1* d){
    if(!d || !d->draw_rect || !d->draw_text)return;
    if(g_showPause.load(std::memory_order_acquire) && g_pauseReady.load()){
        const float w=d->viewport_width,h=d->viewport_height,s=fminf(h/1080.f,w/1600.f);
        if(s<=0)return;
        const float x=w*.955f,y=h*.923f;
        if(GetTickCount64()<bumperNote.load())d->draw_text(d->ctx,x-8*s,y-50*s,viseshim::view(bumperTilts.load()?"LB / RB: ROLL":"LB / RB: TURN"),1.0f*s,1,1,1,1,VISE_TEXT_ALIGN_RIGHT);
        const bool paused=g_pauseWanted.load();
        char key[16]="F2";
        const int vk=g_keys.pause.vk[0];
        if(vk>=VK_F1&&vk<=VK_F24)sprintf_s(key,"F%d",vk-VK_F1+1);
        else if((vk>='A'&&vk<='Z')||(vk>='0'&&vk<='9'))sprintf_s(key,"%c",vk);
        else for(auto& k:kNames)if(k.vk==vk&&strlen(k.name)<7){sprintf_s(key,"%s",k.name);break;}
        d->draw_rect(d->ctx,x-166*s,y-20*s,166*s,40*s,.02f,.035f,.045f,.84f,6*s);
        d->draw_text(d->ctx,x-64*s,y-11*s,viseshim::view(paused?"RESUME":"PAUSE"),1.16f*s,1,1,1,1,VISE_TEXT_ALIGN_RIGHT);
        d->draw_rect(d->ctx,x-53*s,y-14*s,45*s,28*s,.95f,.96f,1,1,4*s);
        d->draw_text(d->ctx,x-30.5f*s,y-10*s,viseshim::view(key),1.05f*s,.03f,.05f,.07f,1,VISE_TEXT_ALIGN_CENTER);
        return;
    }
    auto v=receiveSample();const auto now=GetTickCount64();
    if(!d||!d->draw_rect||!d->draw_text||(now>v.stamp&&now-v.stamp>400)||(!v.menu&&!v.active))return;
    const bool bumper=v.active&&!v.locked&&now<bumperNote.load();
    bool help=v.menu||now<v.started+4000;
    bool warn=v.active&&v.car&&!v.air&&!v.driving&&!v.locked;
    if(!help&&!warn&&!bumper)return;
    const float w=d->viewport_width,h=d->viewport_height,s=fminf(h/1080.f,w/1600.f);
    if(s<=0)return;
    const float x=w*promptRight.load(),y=h*promptBottom.load();
    if(bumper&&!help&&!warn)d->draw_text(d->ctx,x-8*s,y-10*s,viseshim::view(bumperTilts.load()?"LB / RB: ROLL":"LB / RB: TURN"),1.0f*s,1,1,1,1,VISE_TEXT_ALIGN_RIGHT);
    if(!help&&!warn)return;
    // One prompt per row, laid out like the game's own: words, then the buttons.
    auto row=[&](float cy,const char* text,const char* face,float r,float g,float b,bool alone=false){
        const bool chord=v.active&&!alone;          // alone: the button works without D-pad Down
        const float width=(v.active?250.f:158.f)*s;
        d->draw_rect(d->ctx,x-width,cy-18*s,width,36*s,.02f,.035f,.045f,.82f,6*s);
        d->draw_rect(d->ctx,x-32*s,cy-13*s,26*s,26*s,r,g,b,1,13*s);
        d->draw_text(d->ctx,x-19*s,cy-10*s,viseshim::view(face),1.15f*s,.035f,.05f,.07f,1,VISE_TEXT_ALIGN_CENTER);
        float words=x-42*s;
        if(chord){
            d->draw_text(d->ctx,x-43*s,cy-10*s,viseshim::view("+"),1.1f*s,1,1,1,.8f,VISE_TEXT_ALIGN_CENTER);
            d->draw_rect(d->ctx,x-114*s,cy-13*s,60*s,26*s,.94f,.96f,1,1,4*s);
            d->draw_text(d->ctx,x-84*s,cy-10*s,viseshim::view("DOWN"),1.0f*s,.035f,.05f,.07f,1,VISE_TEXT_ALIGN_CENTER);
            words=x-124*s;
        }
        d->draw_text(d->ctx,words,cy-10*s,viseshim::view(text),1.12f*s,1,1,1,1,VISE_TEXT_ALIGN_RIGHT);
    };
    auto startRow=[&](const char* text){
        const WORD b=startButton.load();
        if(b==XINPUT_GAMEPAD_Y)row(y,text,"Y",.97f,.82f,.30f);
        else row(y,text,b==XINPUT_GAMEPAD_RIGHT_THUMB?"R3":"X",.94f,.96f,1);
    };
    if(!v.active){startRow("FREECAM");return;}
    const char* state=v.fixed?(v.locked?"CAMERA FIXED":"FREECAM, FIXED"):v.locked?(v.air||!v.car?"CAMERA LOCKED":v.driving?"LOCKED, AUTO DRIVE":"LOCKED, MANUAL"):
        warn?"AUTO DRIVE OFF":v.driving?"AUTO DRIVE":"FREECAM";
    d->draw_text(d->ctx,x-8*s,y-134*s,viseshim::view(state),1.0f*s,1,warn?.78f:1.f,warn?.35f:1.f,1,VISE_TEXT_ALIGN_RIGHT);
    row(y-84*s,v.locked?"UNLOCK":"LOCK","A",.55f,.85f,.45f);
    if(v.locked)row(y-42*s,v.fixed?"FOLLOW ON":"FOLLOW OFF","B",.95f,.45f,.40f);
    else row(y-42*s,bumperTilts.load()?"LB / RB TO TURN":"LB / RB TO ROLL","R3",.94f,.96f,1,true);
    startRow("EXIT");
}
