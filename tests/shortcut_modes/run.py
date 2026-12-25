from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2];s=(root/'OpenPuck/rf_link.cpp').read_text()
a=s.index('static uint8_t g_shortcutMode');b=s.index('// TX one connected packet',a)
head='''#include <stdint.h>
#include <cassert>
#define SHORTCUT_FEEDBACK 8
#define SHORTCUT_ENABLED 32
uint8_t g_shortcutFlags=63;
uint8_t g_usbMode=4;unsigned long now=100;
unsigned long millis(){return now;}
bool modeValid(uint8_t m){return m<17;}
bool modeSwitchable(uint8_t m){return modeValid(m);}
bool modeIsWake(uint8_t m){return m==16;}
#define MODE_STEAM 0
bool modeIsNs2Ble(uint8_t m){return m==14;}
bool modeHasWebUsb(uint8_t m){return m!=16 && m!=19 && m!=7;}
struct {bool sleep=false;bool suspended(){return sleep;}} USBDevice;
int pulses=0,reboots=0;uint8_t target=255;
void hapticShortcutFeedback(uint8_t slot,uint8_t count){assert(slot<4 && count==1);++pulses;}
void modeSwitchReboot(uint8_t m){++reboots;target=m;}
'''
body='''int main(){
 shortcutModeRequest(1,0);assert(pulses==1 && !reboots);shortcutModeTask();assert(!reboots);
 now=449;shortcutModeTask();assert(!reboots);now=450;shortcutModeTask();assert(reboots==1 && target==1);shortcutModeTask();assert(reboots==1);
 shortcutModeRequest(2,0);now+=100;shortcutModeRequest(4,0);now+=500;shortcutModeTask();assert(reboots==1);
 shortcutModeRequest(3,1);USBDevice.sleep=true;now+=350;shortcutModeTask();assert(reboots==1);USBDevice.sleep=false;
 int before=pulses;shortcutModeRequest(255,0);assert(pulses==before);shortcutModeRequest(4,0);assert(pulses==before+1 && g_shortcutMode==255);
 g_shortcutFlags=32;shortcutModeRequest(2,0);shortcutModeTask();assert(reboots==2 && target==2);g_shortcutFlags=63;shortcutModeRequest(3,0);g_shortcutFlags=0;now+=500;shortcutModeTask();assert(reboots==2);g_shortcutFlags=63;
 now=0xfffffff0u;shortcutModeRequest(5,0);now+=350;shortcutModeTask();assert(reboots==3 && target==5);
 // MODE_WAKE: a suspended bus does not block a switch into wake mode, nor out of it
 USBDevice.sleep=true;now+=10;shortcutModeRequest(16,0);now+=350;shortcutModeTask();assert(reboots==4 && target==16);
 g_usbMode=16;now+=10;shortcutModeRequest(0,0);now+=350;shortcutModeTask();assert(reboots==5 && target==0);
 g_usbMode=4;now+=10;shortcutModeRequest(1,0);assert(g_shortcutMode==255);
 // a mode without WebUSB (19, the GameCube adapter): the chord is its only exit, so a suspended bus (a host with
 // no driver for it suspends the port) does not block it
 g_usbMode=19;now+=10;shortcutModeRequest(0,0);assert(pulses>0 && g_shortcutMode==0);now+=350;shortcutModeTask();assert(reboots==6 && target==0);
 g_usbMode=7;now+=10;shortcutModeRequest(4,0);now+=350;shortcutModeTask();assert(reboots==7 && target==4);
 // a Bluetooth mode: a sleeping PC on the USB side does not hold its shortcuts, and the way back to Steam (only
 // that one) works with the mode shortcuts off
 g_usbMode=14;now+=10;shortcutModeRequest(4,0);now+=350;shortcutModeTask();assert(reboots==8 && target==4);
 g_shortcutFlags=0;shortcutModeRequest(0,0);shortcutModeTask();assert(reboots==9 && target==0);
 shortcutModeRequest(4,0);shortcutModeTask();assert(reboots==9);
 g_usbMode=7;shortcutModeRequest(0,0);shortcutModeTask();assert(reboots==9);g_shortcutFlags=63;
 g_usbMode=4;USBDevice.sleep=false;
}'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td)/'test.cpp';p.write_text(head+s[a:b]+body)
 subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p),'-o',td+'/test'],check=True)
 subprocess.run([td+'/test'],check=True,env={'ASAN_OPTIONS':'detect_leaks=0'})
print('Nonblocking shortcut mode transition and feedback tests passed')
