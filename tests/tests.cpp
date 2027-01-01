#include "../src/DroneLock.cpp"
#include <cassert>
static uint64_t current,args[8],result[4];static unsigned argcalls,requests,clears,cinemaChanges,cinemaHandedBack;
static bool allowed,driving;static unsigned off[128];static int offs;
static bool isOff(const char* n){for(int i=0;i<offs;i++)if(off[i]==actionId(n))return true;return false;}
void initHash(uint64_t h){current=h;argcalls=0;}
void pushArg(uint64_t a){assert(argcalls<8);args[argcalls++]=a;}
uint64_t* respond(){
    result[0]=0;
    switch(current){
    case 0xBD224F14ACBC17C1ull:result[0]=driving;break;
    case 0xEC17F3A2877D9F8Full:result[0]=allowed;break;
    case 0x5ACC207E04945AEFull:result[0]=0x41000000;break;
    case 0xF863094301664992ull:assert(args[0]==0&&args[2]==1&&offs<128);off[offs++]=unsigned(args[1]);break;
    case 0x6BE770A989A03770ull:requests++;break;
    case 0xCC6B9B7C4603EBF7ull:clears++;break;
    // Off is how missions block the cinematic button, so this mod must never send it.
    case 0xD505EC79F6B13A40ull:assert(args[0]==1);cinemaChanges++;break;
    case 0x2FD87D99797956E1ull:assert(args[0]==0);cinemaHandedBack++;break;
    }
    return result;
}
int main(){
    for(int m=0;m<16;m++)
        assert(freecamShortcut(m&1,m&2,m&4,m&8)==(m==1||m==3));
    puts("PASS: F3 and Ctrl+F3 toggle Freecam, Shift and Alt excluded");
    vise_draw_api_v1 hud{};
    hud.viewport_width=2560;hud.viewport_height=1440;
    static int labels;static bool paused;
    hud.draw_rect=[](void*,float x,float y,float w,float h,float,float,float,float,float){
        assert(x>2100 && y>1200 && x+w<2560 && y+h<1440);
    };
    hud.draw_text=[](void*,float,float,vise_str_view_t t,float,float,float,float,float,int32_t){
        assert(strcmp(t.data,(labels%2)?"F2":paused?"RESUME":"PAUSE")==0);++labels;
    };
    g_pauseReady=true;droneHud(nullptr,&hud);assert(!labels);
    g_showPause=true;droneHud(nullptr,&hud);assert(labels==2);
    paused=true;g_pauseWanted=true;droneHud(nullptr,&hud);assert(labels==4);
    g_showPause=false;g_pauseWanted=false;droneHud(nullptr,&hud);assert(labels==4);
    puts("PASS: bottom right Pause and Resume labels, F2 key and hidden on exit");
    XINPUT_GAMEPAD raw{};
    raw.sThumbLX=24000;raw.sThumbLY=-22000;raw.sThumbRX=13000;raw.sThumbRY=-16500;
    raw.bLeftTrigger=40;raw.bRightTrigger=210;
    raw.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_DOWN;
    auto game=raw;cameraControls(game,true);
    assert(!game.sThumbLX&&!game.sThumbLY&&!game.sThumbRX&&!game.sThumbRY);
    assert(!game.bLeftTrigger&&!game.bRightTrigger&&game.wButtons==(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_DOWN));
    assert(axis(raw.sThumbLX)>0&&axis(raw.sThumbLY)<0);
    auto restored=raw;cameraControls(restored,false);assert(!memcmp(&raw,&restored,sizeof(raw)));
    puts("PASS: camera reads sticks, aircraft receives neutral axes, exit restores inputs");
    {
        PadPicker pk;bool on[kPads]{true,true};XINPUT_GAMEPAD p[kPads]{};
        p[0].sThumbLX=3000;                                   // idle pad with a little drift
        assert(pk.pick(on,p)==0);
        p[1].wButtons=XINPUT_GAMEPAD_DPAD_DOWN;assert(pk.pick(on,p)==1);
        p[1].wButtons=0;assert(pk.pick(on,p)==1);             // stays while nothing is touched
        p[1].wButtons=XINPUT_GAMEPAD_A;p[0].wButtons=XINPUT_GAMEPAD_B;assert(pk.pick(on,p)==1);
        p[1].wButtons=0;assert(pk.pick(on,p)==0);
        p[0]={};on[0]=false;assert(pk.pick(on,p)==1);on[1]=false;assert(pk.pick(on,p)==-1);
    }
    {
        const SHORT a[6]={1000,-32768,-5,200,32767,16384};auto q=fromSdl(a,1u<<12|1u<<0|1u<<8);
        assert(q.sThumbLX==1000&&q.sThumbLY==32767&&q.sThumbRY==-200&&q.bLeftTrigger==255&&q.bRightTrigger==128);
        assert(q.wButtons==(XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_RIGHT_THUMB));
        XINPUT_GAMEPAD f{};f.wButtons=XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_DPAD_DOWN;f.sThumbLX=9;
        cameraControls(f,true,true);assert(f.wButtons==XINPUT_GAMEPAD_DPAD_DOWN&&!f.sThumbLX);
        puts("PASS: SDL pad mapping and freecam buttons kept from the game");
    }
    {
        for(auto n:{"Numpad8","num 8","NUM8","VK_NUMPAD8","0x68"})assert(parseKey(n)==VK_NUMPAD8);
        assert(parseKey("f5")==VK_F5&&parseKey("F")=='F'&&parseKey("LShift")==VK_LSHIFT&&parseKey("Mouse1")==VK_LBUTTON);
        assert(parseKey("Num+")==VK_ADD&&parseKey("/")==VK_OEM_2&&!parseKey("Foo")&&!parseKey("F25")&&!parseKey("0x1FF"));
        Bind b;char bad[64];
        assert(parseBind(" w , Numpad8 ; forward",b,bad,64)&&b.has('W')&&b.has(VK_NUMPAD8)&&!b.vk[2]);
        assert(!parseBind("W, Foo",b,bad,64)&&!strcmp(bad,"Foo"));
        assert(parseBind("None",b,bad,64)&&!b.any());assert(!parseBind("",b,bad,64));
        for(auto& a:kActions)assert(parseBind(a.standard,b,bad,64)&&b.any()&&parseBind(a.before,b,bad,64));
        puts("PASS: key names, several keys, notes, None, unknown names");
        wchar_t was[MAX_PATH];wcscpy(was,g_dir);
        wchar_t d[MAX_PATH]=L"C:\\x\\plugins\\.vise-hot\\";leaveCopyFolder(d);assert(!wcscmp(d,L"C:\\x\\plugins\\"));
        leaveCopyFolder(d);assert(!wcscmp(d,L"C:\\x\\plugins\\"));
        GetTempPathW(MAX_PATH,g_dir);wcscat(g_dir,L"dl-ini-test\\");CreateDirectoryW(g_dir,nullptr);
        wchar_t p[MAX_PATH],k[MAX_PATH];swprintf(p,MAX_PATH,L"%lsDroneLock.ini",g_dir);swprintf(k,MAX_PATH,L"%ls.before-1.2.0",p);
        DeleteFileW(k);
        auto put=[&](const char* t){FILE* f=_wfopen(p,L"wb");fputs(t,f);fclose(f);};
        put("[Keys]\nToggle = F5\nForward = Num8\nBack = K ; mine\nUp = Wrong\n[Tuning]\nSpeed = 12\n");
        loadIni();
        assert(g_keys.toggle.has(VK_F5)&&!g_keys.toggle.has(VK_F3));
        assert(g_keys.fwd.has('W')&&g_keys.fwd.has(VK_NUMPAD8));                     // unchanged line gets the pair
        assert(g_keys.back.has('K')&&!g_keys.back.has('S'));                         // own change is kept
        assert(g_keys.up.has('E')&&g_speed==12.f&&g_keys.left.has('A'));
        assert(GetFileAttributesW(k)!=INVALID_FILE_ATTRIBUTES);
        put("[Keys]\nLayout = 2\nForward = Num8\nBack = None\n");loadIni();       // from now on taken literally
        assert(!g_keys.fwd.has('W')&&g_keys.fwd.has(VK_NUMPAD8)&&!g_keys.back.any()&&g_keys.toggle.has(VK_F3));
        DeleteFileW(p);loadIni();
        for(auto& a:kActions){Bind w;assert(parseBind(a.standard,w,bad,64)&&!memcmp(&(g_keys.*a.bind),&w,sizeof w));}
        g_speed=8;wcscpy(g_dir,was);
        puts("PASS: DroneLock.ini upgrade, own keys, fresh file");
        wheelNow=2;assert(notches(g_keys.speedUp)==2&&!notches(g_keys.speedDown));wheelNow=-1;assert(notches(g_keys.speedDown)==1);wheelNow=0;
    }
    puts("PASS: two controllers, the one in use is followed");
    vhInit=initHash;vhPush=pushArg;vhCall=respond;
    FlightSession vehicle{};DroneSample sample{};sample.stamp=400;
    vehicle.drive(sample);assert(!requests&&!sample.driving);
    allowed=true;vehicle.drive(sample);vehicle.drive(sample);assert(requests==1);
    driving=true;vehicle.drive(sample);assert(sample.driving);
    vehicle.finish();assert(clears==1&&cinemaChanges==1&&cinemaHandedBack==1);
    FlightSession prior{};prior.drive(sample);prior.finish();assert(clears==1&&requests==1&&cinemaChanges==1&&cinemaHandedBack==1);
    puts("PASS: the cinematic button is the player's again after Follow Drone");
    puts("PASS: vehicle request, eligibility, cleanup, pre-existing Auto Drive");
    assert(actionId("input_jump")==0xd9d0e1c0u);
    assert(actionId("input_parachute_turn_lr")==0x8ec920bfu&&actionId("input_cinematic_cam")==0x620a6c5eu);
    offs=0;reserveFlightControls();
    assert(isOff("input_parachute_turn_lr")&&isOff("input_parachute_pitch_ud")&&isOff("input_parachute_brake_left")&&isOff("input_parachute_detach")&&isOff("input_move_lr"));
    assert(!isOff("input_parachute_deploy"));
    puts("PASS: parachute stays on course while framing, can still be opened");
    offs=0;reserveStartButton(XINPUT_GAMEPAD_X,false);assert(isOff("input_cinematic_cam")&&isOff("input_cinematic_cam_hold"));
    offs=0;reserveStartButton(XINPUT_GAMEPAD_RIGHT_THUMB,false);assert(!isOff("input_cinematic_cam")&&!isOff("input_jump")&&isOff("input_look_behind"));
    offs=0;reserveStartButton(XINPUT_GAMEPAD_RIGHT_THUMB,true);assert(isOff("input_cinematic_cam"));
    puts("PASS: start button X, Y or R3, Cinematic Camera kept or hidden to match");
    DroneChord chord;
    assert(!chord.edge(false,true,false,false));
    assert(!chord.edge(true,true,false,false));
    assert(!chord.edge(true,false,false,false));
    assert(chord.edge(true,true,false,false)==1);
    assert(!chord.edge(true,true,false,true));
    assert(!chord.edge(false,false,true,true));            // B alone is nobody's exit any more
    {DroneChord b;assert(!b.edge(true,false,true,true,false,false));assert(!b.edge(true,false,false,true,false,true));
     assert(b.edge(true,false,true,true,false,true)==3&&!b.edge(true,false,true,true,false,true));
     assert(!b.edge(false,false,false,true,false,true)&&!b.edge(false,false,true,true,false,true));
     assert(b.edge(true,true,false,true,false,true)==-1);}
    puts("PASS: Down + B switches follow only while locked, the start button exits");
    assert(axis(350)==0&&axis(-32768)==-1&&axis(32767)==1);
    CamFrame f{};f.pos={2,-5,1,1};f.fwd={0,1,0,0};f.right={1,0,0,0};f.up={0,0,1,0};f.fov=53;
    FlyingCamera c;
    DroneSample v{};v.id=1;v.target={34,32,0,0};
    c.step(f,v,.033f);assert(fabsf(f.pos.x-2)<.001&&f.fov==53);
    v.target.x+=3;c.step(f,v,.033f);assert(fabsf(f.pos.x-5)<.001);
    v.strafe=1;v.lift=1;c.step(f,v,.033f);assert(f.pos.x>5&&f.pos.z>1);
    v.tilt=1;v.pan=1;v.zoom=-1;
    for(int i=0;i<300;i++)c.step(f,v,.033f);
    assert(f.fov==12&&finite3(f.pos)&&fabsf(dot3(f.right,f.fwd))<.001f&&fabsf(dot3(f.up,f.up)-1)<.001f);
    puts("PASS: chord edges, deadzone, anchor tracking, flight, rotation, zoom");

    assert(bumperYaw(XINPUT_GAMEPAD_LEFT_SHOULDER,0)<0);
    assert(bumperYaw(XINPUT_GAMEPAD_RIGHT_SHOULDER,0)>0);
    assert(bumperYaw(XINPUT_GAMEPAD_RIGHT_SHOULDER|XINPUT_GAMEPAD_LEFT_SHOULDER,1)==0);
    DroneChord controls;
    assert(controls.edge(true,false,false,true,true)==2);
    assert(!controls.edge(true,false,false,true,true,true));
    assert(!controls.edge(false,false,true,true,false,true));
    assert(controls.edge(true,false,false,true,true,true)==2);
    assert(controls.edge(true,true,false,true,false,true)==-1);
    DroneSample follow{};follow.id=5;follow.target={1,2,3,0};
    CamFrame shot{};shot.pos={1,-3,6,1};shot.fwd={0,1,0,0};
    shot.up={0,0,1,0};shot.right={1,0,0,0};shot.fov=47;
    FlyingCamera cam;cam.step(shot,follow,.03f);
    cam.velocity={3,1,2,0};cam.pan=.9f;cam.tilt=-.5f;
    follow.locked=true;follow.headingValid=true;follow.heading=0;
    follow.lift=follow.strafe=follow.zoom=follow.pan=1;
    cam.step(shot,follow,.03f);
    assert(shot.pos.y==-3&&shot.pos.x==1&&shot.pos.z==6&&shot.fov==47);
    follow.target={3,4,203,0};follow.heading=1.57079633f;
    cam.step(shot,follow,.03f);
    assert(fabsf(shot.pos.x-8)<.001&&fabsf(shot.pos.y-4)<.001&&shot.pos.z==206);
    assert(fabsf(shot.fwd.x+1)<.001&&fabsf(shot.fwd.y)<.001&&shot.fov==47);
    for(int i=0;i<1000;i++){
        follow.heading=remainderf(.02f*i,6.2831853f);
        cam.step(shot,follow,.03f);
        assert(fabsf(hypotf(cam.offset.x,cam.offset.y)-5)<.001f);
        assert(fabsf(dot3(cam.offset,shot.fwd)+5)<.001f);
    }
    auto last=shot;follow.locked=false;follow.lift=follow.strafe=follow.zoom=follow.pan=0;
    cam.step(shot,follow,.03f);assert(fabsf(last.pos.x-shot.pos.x)<.001f&&last.fov==shot.fov);
    FlightSession lock{};lock.flying=true;lock.ownCam=lock.ownDrive=true;
    lock.setLock(true,10);lock.takeover(true,false,20);assert(!lock.manual&&lock.ownDrive);
    lock.takeover(false,false,30);lock.takeover(true,false,40);
    assert(lock.manual&&lock.locked&&lock.flying&&!lock.ownDrive&&!lock.ownCam);
    {   // LT and RT belong to the game's Auto Drive speed while it runs; steering takes over.
        FlightSession p{};p.flying=p.ownCam=p.ownDrive=true;p.start=0;p.setLock(true,5000);
        p.watchAuto(true,5000);p.takeover(false,false,5010);
        for(int t=5020;t<9000;t+=20){p.watchAuto(true,t);p.takeover(false,(t/200)&1,t);}
        assert(!p.manual&&p.ownDrive&&p.ownCam);
        p.watchAuto(false,9000);p.watchAuto(true,9200);p.watchAuto(false,9300);p.watchAuto(false,9600);
        assert(!p.manual&&p.ownDrive);                    // a short gap is not the end
        auto q=p;q.takeover(true,false,9610);assert(q.manual&&!q.ownDrive&&q.locked);
        p.watchAuto(false,9700);assert(p.manual&&!p.ownDrive&&!p.ownCam&&p.locked&&p.flying);
        FlightSession soon{};soon.ownDrive=true;soon.start=100;soon.setLock(true,200);
        soon.takeover(false,false,210);soon.takeover(false,true,220);assert(!soon.manual);   // still starting
        soon.takeover(false,true,4400);assert(soon.manual);  // it never started: pedals drive
        FlightSession own{};own.setLock(true,10000);own.takeover(false,false,10010);
        own.takeover(false,true,10020);assert(own.manual);   // no Auto Drive: pedals drive
        FlightSession open{};open.watchAuto(true,1);open.watchAuto(false,2);open.watchAuto(false,900);
        assert(!open.manual&&!open.autoOn);                  // while framing nothing is taken over
        puts("PASS: Auto Drive speed keys, steering takeover, hand back when it ends");
    }
    driving=false;lock.drive(sample);assert(requests==1);
    lock.setLock(false,50);assert(!lock.locked&&!lock.manual);
    sample.air=true;lock.drive(sample);assert(requests==1&&!lock.ownCam);
    {   // Aiming while locked: the shot steps aside and comes back
        SetEnvironmentVariableW(L"VI_AIM_VIEW",nullptr);assert(!sightInUse(1000));
        auto say=[](ULONGLONG t){wchar_t b[32];swprintf(b,32,L"%llu",t);SetEnvironmentVariableW(L"VI_AIM_VIEW",b);};
        say(1200);assert(sightInUse(1000)&&!sightInUse(1200)&&!sightInUse(5000));
        say(90000);assert(!sightInUse(1000));SetEnvironmentVariableW(L"VI_AIM_VIEW",L"x");assert(!sightInUse(1000));
        SetEnvironmentVariableW(L"VI_AIM_VIEW",nullptr);
        StepAside a;assert(!a.step(true,false,1000)&&a.step(true,true,1010)&&a.step(true,false,1100)&&!a.step(true,false,1161));
        assert(a.step(true,true,2000)&&!a.step(false,true,2001)&&!a.step(true,false,2002));
        puts("PASS: locked shot steps aside while aiming and returns, no other mod needed");
    }
    DroneChord leave;
    assert(leave.edge(true,false,true,true,false,true)==3);
    assert(!leave.edge(true,false,true,true,false,true));
    XINPUT_GAMEPAD press{};bool heldB=false;
    press.wButtons=XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_DPAD_DOWN;hideExitChord(press,true,heldB);
    assert(press.wButtons==XINPUT_GAMEPAD_DPAD_DOWN);
    press.wButtons=XINPUT_GAMEPAD_B;hideExitChord(press,false,heldB);assert(!press.wButtons);
    press.wButtons=0;hideExitChord(press,false,heldB);
    press.wButtons=XINPUT_GAMEPAD_B;hideExitChord(press,true,heldB);assert(press.wButtons==XINPUT_GAMEPAD_B);
    puts("PASS: Down + B hidden from the game until released");

    // Rigid aircraft mount against a fake entity laid out like the game's.
    alignas(16) static BYTE heli[0x100]{};
    auto pose=[&](float yaw,float pitch,float bank,float px,float py,float pz){
        float cy=cosf(yaw),sy=sinf(yaw),cp=cosf(pitch),sp=sinf(pitch),cb=cosf(bank),sb=sinf(bank);
        Vec4 fw{cy*cp,sy*cp,sp,0},r0{sy,-cy,0,0},u0{-cy*sp,-sy*sp,cp,0};
        Vec4 r{r0.x*cb+u0.x*sb,r0.y*cb+u0.y*sb,r0.z*cb+u0.z*sb,0},u{u0.x*cb-r0.x*sb,u0.y*cb-r0.y*sb,u0.z*cb-r0.z*sb,0};
        memcpy(heli+0x40,&r,12);memcpy(heli+0x50,&fw,12);memcpy(heli+0x60,&u,12);
        short cell[2]={short(floorf(px/32)),short(floorf(py/32))};
        float p[3]={px-32*cell[0],py-32*cell[1],pz};
        memcpy(heli+0x70,p,12);memcpy(heli+0x7C,cell,4);
    };
    pose(.3f,0,0,-3000,350,100);
    DroneSample air{};air.id=9;air.active=air.car=air.air=true;air.target={-2999.6f,350.5f,100.4f,0};
    CamFrame fr{};fr.pos={8.7f,-1.2f,101,1};fr.fwd={0,1,0,0};fr.right={1,0,0,0};fr.up={0,0,1,0};fr.fov=60;
    FlyingCamera rigid;rigid.step(fr,air,.016f);
    auto framed=fr;
    air.locked=true;air.craft=(uintptr_t)heli;rigid.step(fr,air,.016f);
    assert(fabsf(fr.pos.x-framed.pos.x)<.002f&&fabsf(fr.pos.z-framed.pos.z)<.002f&&fabsf(fr.fwd.y-framed.fwd.y)<.001f);
    auto inBody=[&](Vec4& at,Vec4& dir,Vec4& up){
        Rig g;assert(readRig((uintptr_t)heli,air.target,g));
        auto b=localPivot(g.pos,fr.pos);
        at=FlyingCamera::into(g,{fr.pos.x-b.x,fr.pos.y-b.y,fr.pos.z-b.z,0});
        dir=FlyingCamera::into(g,fr.fwd);up=FlyingCamera::into(g,fr.up);
    };
    Vec4 a0,d0,u0,a1,d1,u1;inBody(a0,d0,u0);
    for(int i=0;i<4000;i++){
        float t=i*.016f,px=-3000+40*t,py=350+15*t,pz=100+5*sinf(t);
        pose(.3f+.4f*t,-.45f*sinf(t),.7f*sinf(.7f*t),px,py,pz);
        // The script's player position lags and wobbles; the mount must not care.
        air.target={px+.4f*sinf(9*t)-.6f,py+.5f,pz+.4f,0};
        fr.fwd={0,1,0,0};fr.pos={remainderf(px,32.f),remainderf(py,32.f),pz,1};
        rigid.step(fr,air,.016f);inBody(a1,d1,u1);
        assert(fabsf(a1.x-a0.x)<.004f&&fabsf(a1.y-a0.y)<.004f&&fabsf(a1.z-a0.z)<.004f);
        assert(dot3(d1,d0)>.99999f&&dot3(u1,u0)>.99999f&&fr.fov==60&&fr.pos.w==1);
    }
    auto before=fr;air.locked=false;air.craft=0;rigid.step(fr,air,.0001f);
    assert(dot3(before.fwd,fr.fwd)>.9999f&&dot3(before.up,fr.up)>.9999f&&fabsf(before.pos.x-fr.pos.x)<.01f);
    for(int i=0;i<200;i++)rigid.step(fr,air,.016f);
    assert(fabsf(fr.right.z)<.001f);
    air.locked=true;air.craft=1;rigid.step(fr,air,.016f);assert(finite3(fr.pos)&&!rigid.mount);
    memset(heli,0,sizeof heli);air.craft=(uintptr_t)heli;rigid.step(fr,air,.016f);assert(finite3(fr.pos)&&!rigid.mount);
    puts("PASS: aircraft lock is rigid through pitch, bank, turns and cells, unlock is seamless, bad data falls back");

    // Far camera, real tiles: entering must not move the view, and tile changes must not show.
    auto tile=[](CamFrame& c,float x,float y,float z){
        short k[2]={short(floorf(x/32)),short(floorf(y/32))};
        c.pos.x=x-32*k[0];c.pos.y=y-32*k[1];c.pos.z=z;memcpy(&c.pos.w,k,4);
    };
    auto world=[](const CamFrame& c){short k[2];memcpy(k,&c.pos.w,4);return Vec4{c.pos.x+32*k[0],c.pos.y+32*k[1],c.pos.z,0};};
    for(int useCraft=0;useCraft<2;useCraft++)for(int a=0;a<360;a+=7)for(int k=0;k<5;k++){
        const float far_=k==0?.2f:k==1?3.f:k==2?17.f:k==3?24.f:60.f;
        float px=-4426+a*.9f,py=3296.7f,cx=px+far_*cosf(a*.0174533f),cy=py+far_*sinf(a*.0174533f);
        pose(.2f,.1f,-.2f,px+.8f,py-.5f,408);
        DroneSample e{};e.id=100+a;e.active=e.car=e.air=true;e.target={px,py,408.6f,0};e.craft=useCraft?(uintptr_t)heli:0;
        CamFrame c{};tile(c,cx,cy,412);c.fwd={0,1,0,0};c.right={1,0,0,0};c.up={0,0,1,0};c.fov=60;
        FlyingCamera fly;fly.step(c,e,.016f);auto w=world(c);
        assert(fabsf(w.x-cx)<.01f&&fabsf(w.y-cy)<.01f&&fabsf(w.z-412)<.01f);
        // The game camera swings into other tiles; the drone view must hold.
        for(int i=0;i<40;i++){
            e.craft=(useCraft&&i%13!=5)?(uintptr_t)heli:0;   // and a lost lookup must not jump
            tile(c,cx+20*sinf(i*.7f),cy+20*cosf(i*.9f),412);
            fly.step(c,e,.016f);w=world(c);
            assert(fabsf(w.x-cx)<.02f&&fabsf(w.y-cy)<.02f&&fabsf(w.z-412)<.02f);
        }
        e.locked=true;e.craft=useCraft?(uintptr_t)heli:0;
        for(int i=0;i<40;i++){
            tile(c,cx+20*sinf(i*.7f),cy+20*cosf(i*.9f),412);
            fly.step(c,e,.016f);w=world(c);
            assert(fabsf(w.x-cx)<.02f&&fabsf(w.y-cy)<.02f&&fabsf(w.z-412)<.02f);
        }
    }
    puts("PASS: no jump on entry, across tiles, on lock, or when the aircraft lookup drops out");
    for(int useCraft=0;useCraft<2;useCraft++){   // follow off: the shot stays put while he leaves, back on: no jump
        float px=-4426,py=3296.7f;auto body=[&]{pose(.4f,.2f,-.5f,px+.8f,py-.5f,408);};body();
        DroneSample e{};e.id=900+useCraft;e.active=e.car=e.air=true;e.target={px,py,408.6f,0};e.craft=useCraft?(uintptr_t)heli:0;
        CamFrame c{};tile(c,px+9,py-4,412);c.fwd={0,1,0,0};c.right={1,0,0,0};c.up={0,0,1,0};c.fov=60;
        FlyingCamera fly;fly.step(c,e,.016f);e.locked=true;for(int i=0;i<5;i++){tile(c,px+3,py,410);fly.step(c,e,.016f);}
        const auto w0=world(c);const Vec4 dir0=c.fwd,up0=c.up;
        e.fixed=true;
        for(int i=0;i<6000;i++){                 // up to 3 km away, turning all the time
            px+=.5f;py-=.2f;body();e.target={px,py,408.6f,0};e.headingValid=true;e.heading=i*.01f;
            tile(c,px+5*sinf(i*.1f),py+5*cosf(i*.1f),410);fly.step(c,e,.016f);const auto w=world(c);
            assert(fabsf(w.x-w0.x)<.02f&&fabsf(w.y-w0.y)<.02f&&fabsf(w.z-w0.z)<.02f);
            assert(dot3(c.fwd,dir0)>.9999f&&dot3(c.up,up0)>.9999f);
        }
        e.locked=false;e.strafe=1;for(int i=0;i<60;i++){tile(c,px,py,410);fly.step(c,e,.016f);}   // it can still be moved
        const auto w1=world(c);assert(hypotf(w1.x-w0.x,w1.y-w0.y)>1.f&&hypotf(w1.x-w0.x,w1.y-w0.y)<30.f);
        e.strafe=0;e.locked=true;tile(c,px,py,410);fly.step(c,e,.016f);
        px=w1.x+6;py=w1.y+2;body();e.target={px,py,408.6f,0};tile(c,px,py,410);fly.step(c,e,.016f);const auto w2=world(c);
        e.fixed=false;tile(c,px,py,410);fly.step(c,e,.016f);auto w3=world(c);
        assert(fabsf(w3.x-w2.x)<.02f&&fabsf(w3.y-w2.y)<.02f&&fabsf(w3.z-w2.z)<.02f);
        px+=20;body();e.target={px,py,408.6f,0};tile(c,px,py,410);fly.step(c,e,.016f);w3=world(c);
        assert(fabsf(w3.x-w2.x-20)<.05f&&fabsf(w3.y-w2.y)<.05f);
    }
    puts("PASS: follow off keeps the camera in place for kilometres, back on without a jump");

    assert(padAllowed(true,false,false)&&padAllowed(false,true,false));
    assert(!padAllowed(false,true,true)&&!padAllowed(false,false,false));
    {   // Focus lost, then the script stalls, then returns: same shot throughout.
        DroneSample q{};q.id=77;q.active=q.locked=true;q.target={34,32,0,0};q.stamp=GetTickCount64();
        auto cam=[]{CamFrame c{};short k[2]={1,1};c.pos={4,-3,2,0};memcpy(&c.pos.w,k,4);c.fwd={0,1,0,0};c.right={1,0,0,0};c.up={0,0,1,0};c.fov=50;return c;};
        g_on=false;sendSample(q);auto a1=cam();assert(droneFrame(&a1,.016f,q.stamp,false,true));
        auto a2=cam();a2.pos.x+=3;assert(droneFrame(&a2,.016f,q.stamp+20,false,false));   // no focus
        assert(fabsf(a2.pos.x-a1.pos.x)<.001f);
        auto a3=cam();assert(droneFrame(&a3,.016f,q.stamp+5000,false,false)&&fabsf(a3.pos.x-a1.pos.x)<.001f);  // map open, world still
        auto b3=cam();b3.pos.x+=2;assert(!droneFrame(&b3,.016f,q.stamp+5100,false,false)); // world moves without the script
        q.stamp+=6000;sendSample(q);auto a4=cam();a4.pos.y+=4;
        assert(droneFrame(&a4,.016f,q.stamp,false,true)&&fabsf(a4.pos.x-a1.pos.x)<.001f&&fabsf(a4.pos.y-a1.pos.y)<.001f);
        q.active=false;sendSample(q);auto a5=cam();droneFrame(&a5,.016f,q.stamp+10,false,true);
        auto a6=cam();assert(!droneFrame(&a6,.016f,q.stamp+2000,false,true));
    }
    {   // Starting takes over the picture from before the press, whatever the game shows by then.
        g_freq.QuadPart=1000;lastTick=0;
        auto at=[](float wx,float wy,float z,Vec4 fwd,Vec4 right,Vec4 up,float fov){CamFrame c{};short k[2]={short(floorf(wx/32)),short(floorf(wy/32))};
            c.pos={wx-32*k[0],wy-32*k[1],z,0};memcpy(&c.pos.w,k,4);c.fwd=fwd;c.right=right;c.up=up;c.fov=fov;return c;};
        const Vec4 N{0,1,0,0},E{1,0,0,0},W{-1,0,0,0},U{0,0,1,0},S{0,-1,0,0};
        auto chase=[&](float y){return at(100,y-7,12,N,E,U,50);};
        auto cine=[&](float y){const float a=.2f;return at(140,y+10,11,W,{0,cosf(a),sinf(a),0},{0,-sinf(a),cosf(a),0},9);};   // far off, long lens, tilted
        auto same=[&](const CamFrame& a,const CamFrame& b){auto p=EntryView::world(a),q=EntryView::world(b);
            return fabsf(p.x-q.x)<.02f&&fabsf(p.y-q.y)<.02f&&fabsf(p.z-q.z)<.02f&&dot3(a.fwd,b.fwd)>.9999f&&dot3(a.right,b.right)>.9999f&&fabsf(a.fov-b.fov)<.01f;};
        ULONGLONG ms=GetTickCount64()+100000;LONGLONG t=5000;float y=200;static unsigned id=900;
        auto idle=[&](auto shot,int n,DroneSample v){for(int i=0;i<n;i++){y+=.3f;auto c=shot(y);const auto was=c;assert(!droneFrame(&c,.016f,ms,false,true,t+=16));assert(same(c,was));}};
        auto run=[&](auto before,auto held,auto after,bool wantHeld){
            DroneSample v{};v.stamp=ms;sendSample(v);idle(before,40,v);
            v.heldAt=t+1;v.heldTarget={100,y,10,0};v.menu=true;
            idle(held,2,v);sendSample(v);idle(held,20,v);                            // the script's word comes two frames late
            v.pressedAt=t+1;v.pressedTarget={100,y,10,0};auto want=wantHeld?before(y):held(y);
            v.active=true;v.id=++id;y+=.3f;v.target={100,y,10,0};want.pos.y+=.3f;sendSample(v);
            auto c=after(y);assert(droneFrame(&c,.0001f,ms,false,true,t+=16));assert(same(c,want));
            v.zoom=1;sendSample(v);auto d=after(y);assert(droneFrame(&d,.0001f,ms,false,true,t+=16)&&fabsf(d.fov-want.fov)<.02f);    // no jump in zoom
            v={};v.stamp=ms;sendSample(v);auto e=before(y);droneFrame(&e,.016f,ms,false,true,t+=16);auto g=before(y);assert(!droneFrame(&g,.016f,ms+=3000,false,true,t+=3000));};
        run(cine,cine,cine,false);                       // from the cinematic camera
        run(chase,chase,cine,false);                     // starting turned the cinematic camera on
        run(cine,chase,chase,true);                      // D-pad Down already dropped out of it
        run(chase,chase,chase,false);
        {   // The game cuts to its next shot on its own, long after D-pad Down: that one counts.
            DroneSample v{};v.stamp=ms;sendSample(v);idle(chase,40,v);v.heldAt=t+1;v.heldTarget={100,y,10,0};v.menu=true;sendSample(v);
            idle(chase,60,v);idle(cine,20,v);v.pressedAt=t+1;v.pressedTarget=v.target={100,y,10,0};v.active=true;v.id=++id;sendSample(v);
            auto c=cine(y);const auto want=c;assert(droneFrame(&c,.0001f,ms,false,true,t+=16)&&same(c,want));
            v={};v.stamp=ms;sendSample(v);auto e=chase(y);droneFrame(&e,.016f,ms,false,true,t+=16);auto g=chase(y);assert(!droneFrame(&g,.016f,ms+3000,false,true,t+=3000));
        }
        puts("PASS: the drone starts from the picture on screen, cinematic or not, with its tilt and zoom");
    }
    {   // Tilting the horizon: R3 hands the bumpers over, both straighten, the tilt stays through a lock.
        constexpr WORD L=XINPUT_GAMEPAD_LEFT_SHOULDER,R=XINPUT_GAMEPAD_RIGHT_SHOULDER,T=XINPUT_GAMEPAD_RIGHT_THUMB,D=XINPUT_GAMEPAD_DPAD_DOWN;
        Bumpers b;b.begin();b.step(T|D,1);b.step(T,2);assert(!b.tilts&&!b.noteUntil);          // still held from the start
        assert(b.turning(L)==L&&b.bank(L)==0);
        b.step(0,3);b.step(T|D,4);b.step(0,5);assert(!b.tilts);b.step(T,6);b.step(T,7);assert(b.tilts&&b.noteUntil>6);b.step(0,8);
        assert(b.turning(L|T)==T&&b.bank(L)==1&&b.bank(R)==-1&&b.bank(0)==0&&b.bank(L|R)==0&&Bumpers::level(L|R)&&!Bumpers::level(R));
        b.step(T,9);assert(!b.tilts&&b.bank(R)==0);
        FlyingCamera cam;DroneSample v{};v.id=4242;v.target={34,32,0,0};
        auto shot=[]{CamFrame f{};f.pos={2,-5,1,1};f.fwd={0,1,0,0};f.right={1,0,0,0};f.up={0,0,1,0};f.fov=50;return f;};
        auto f=shot();cam.step(f,v,.016f);assert(fabsf(f.right.z)<.001f);
        v.bank=1;for(int i=0;i<60;i++){f=shot();cam.step(f,v,.016f);}
        const float want=60*.016f*g_rollRate*.017453293f;
        assert(fabsf(cam.roll-want)<.01f&&f.right.z>.3f&&fabsf(dot3(f.right,f.fwd))<.001f&&fabsf(f.fwd.y-1)<.001f);      // tilted right, aim unchanged
        v.bank=0;for(int i=0;i<200;i++){f=shot();cam.step(f,v,.016f);}assert(fabsf(cam.roll-want)<.01f);                // stays
        v.locked=true;for(int i=0;i<200;i++){f=shot();cam.step(f,v,.016f);}assert(fabsf(f.right.z-sinf(want))<.01f);
        v.locked=false;v.level=true;for(int i=0;i<200;i++){f=shot();cam.step(f,v,.016f);}assert(cam.roll==0&&fabsf(f.right.z)<.001f);
        v.level=false;v.bank=-1;for(int i=0;i<700;i++){f=shot();cam.step(f,v,.016f);}assert(fabsf(cam.roll)<=3.1416f&&finite3(f.right));    // all the way round
        v.id=4243;v.bank=0;f=shot();cam.step(f,v,.016f);assert(cam.roll==0&&cam.bank==0);
        puts("PASS: R3 switches the bumpers to tilt, the tilt stays, both bumpers straighten it");
    }
    {   // B or A still held as the map closes belongs to the map; the next press counts.
        DroneChord m;m.absorb();
        assert(!m.edge(false,false,true,true));assert(!m.edge(false,false,false,true));assert(m.edge(true,true,false,true)==-1);
        lastTick=0;assert(!scriptStalled(5000));lastTick=1000;assert(!scriptStalled(1300)&&scriptStalled(1500));lastTick=0;
    }
    puts("PASS: shot survives the map, lost focus and a stalled script, controller ignored only when minimised");

    static char seen[256];static float low,edge;
    hud.draw_rect=[](void*,float x,float y,float w,float h,float,float,float,float,float){
        assert(x>1900&&x+w<=2560&&y>1020&&y+h<1440);edge=fmaxf(edge,x+w);low=fmaxf(low,y+h);};
    hud.draw_text=[](void*,float,float,vise_str_view_t t,float,float,float,float,float,int32_t){strcat(seen,t.data);strcat(seen,"|");};
    auto shown=[&](bool active,bool locked){
        DroneSample p{};p.stamp=GetTickCount64();p.menu=true;p.active=active;p.locked=locked;p.car=p.air=true;
        sendSample(p);seen[0]=0;droneHud(nullptr,&hud);return seen;
    };
    assert(!strcmp(shown(true,true),"CAMERA LOCKED|A|+|DOWN|UNLOCK|B|+|DOWN|FOLLOW OFF|R3|+|DOWN|EXIT|"));
    bumperTilts=false;assert(!strcmp(shown(true,false),"FREECAM|A|+|DOWN|LOCK|R3|LB / RB TO ROLL|R3|+|DOWN|EXIT|"));
    bumperTilts=true;assert(!strcmp(shown(true,false),"FREECAM|A|+|DOWN|LOCK|R3|LB / RB TO TURN|R3|+|DOWN|EXIT|"));
    bumperNote=GetTickCount64()+2000;assert(!strstr(shown(true,false),"RB: ROLL"));            // the row says it already
    {DroneSample p{};p.stamp=GetTickCount64();p.active=true;p.started=1;p.car=p.air=true;sendSample(p);seen[0]=0;droneHud(nullptr,&hud);assert(!strcmp(seen,"LB / RB: ROLL|"));
     p.locked=true;sendSample(p);seen[0]=0;droneHud(nullptr,&hud);assert(!*seen);}
    bumperNote=0;bumperTilts=false;
    {DroneSample p{};p.stamp=GetTickCount64();p.menu=p.active=p.locked=p.fixed=true;sendSample(p);seen[0]=0;droneHud(nullptr,&hud);
     assert(!strcmp(seen,"CAMERA FIXED|A|+|DOWN|UNLOCK|B|+|DOWN|FOLLOW ON|R3|+|DOWN|EXIT|"));}
    assert(!strcmp(shown(false,false),"R3|FREECAM|"));
    startButton=XINPUT_GAMEPAD_X;assert(!strcmp(shown(false,false),"X|FREECAM|"));
    startButton=XINPUT_GAMEPAD_Y;assert(!strcmp(shown(false,false),"Y|FREECAM|"));
    startButton=XINPUT_GAMEPAD_RIGHT_THUMB;
    assert(edge>2490&&low>1220&&low<1240);
    puts("PASS: separate lock, follow and exit prompts at lower right");
    puts("PASS: bumper yaw, lock controls, level turns, climb, drift, unlock, takeover, aircraft exclusion");
}
