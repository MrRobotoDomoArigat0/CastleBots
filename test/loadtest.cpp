// Wine sanity harness: loads dinput8.dll (proxy) from its own folder, calls DirectInput8Create,
// then runs a small D3D9 render loop and injects F7/arrow keys to exercise the menu.
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>
static const GUID IID_IDirectInput8A_ = {0xBF798030,0x483A,0x4DA2,{0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00}};
typedef HRESULT (WINAPI *PFN)(HINSTANCE, DWORD, REFIID, LPVOID*, void*);
static void Key(WORD vk, bool up){ INPUT in={}; in.type=INPUT_KEYBOARD; in.ki.wVk=vk; in.ki.dwFlags=up?KEYEVENTF_KEYUP:0; SendInput(1,&in,sizeof(in)); }
static void SaveBmp(IDirect3DDevice9* dev, const char* path, int w, int h){
  IDirect3DSurface9 *bb=0,*sys=0; dev->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb);
  dev->CreateOffscreenPlainSurface(w,h,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&sys,0);
  if(bb&&sys&&SUCCEEDED(dev->GetRenderTargetData(bb,sys))){ D3DLOCKED_RECT lr; sys->LockRect(&lr,0,D3DLOCK_READONLY);
    FILE* f=fopen(path,"wb"); BITMAPFILEHEADER fh={}; BITMAPINFOHEADER ih={}; ih.biSize=sizeof(ih); ih.biWidth=w; ih.biHeight=-h; ih.biPlanes=1; ih.biBitCount=32;
    fh.bfType=0x4D42; fh.bfOffBits=sizeof(fh)+sizeof(ih); fh.bfSize=fh.bfOffBits+w*h*4; fwrite(&fh,sizeof(fh),1,f); fwrite(&ih,sizeof(ih),1,f);
    for(int y=0;y<h;y++) fwrite((char*)lr.pBits+y*lr.Pitch,4,w,f); fclose(f); sys->UnlockRect(); printf("saved %s\n",path);}
  if(bb)bb->Release(); if(sys)sys->Release(); }
struct XS { DWORD pkt; WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; };
typedef DWORD (WINAPI *PGS)(DWORD, XS*);
static PGS g_xgs; static DWORD g_last[4]={9,9,9,9}; static WORD g_lb[4]; static SHORT g_llx[4];
static void PollX(int frame){ if(!g_xgs) return; for(DWORD i=0;i<4;i++){ XS s={}; DWORD r=g_xgs(i,&s);
  if(r!=g_last[i]){ printf("[frame %d] xinput %lu -> %s\n",frame,i,r==0?"CONNECTED":"not connected"); g_last[i]=r; }
  if(r==0 && (s.b!=g_lb[i] || s.lx!=g_llx[i])){ printf("[frame %d] xinput %lu buttons=0x%04x lx=%d\n",frame,i,s.b,s.lx); g_lb[i]=s.b; g_llx[i]=s.lx; } } }
static int g_frame=0;
static LRESULT CALLBACK CountProc(HWND h, UINT m, WPARAM wp, LPARAM lp){
  if(m==WM_KEYDOWN||m==WM_KEYUP||m==WM_CHAR||m==WM_SYSKEYDOWN) printf("[frame %d] game window got msg 0x%x vk 0x%02x\n",g_frame,m,(unsigned)wp);
  return DefWindowProcA(h,m,wp,lp); }
static BOOL CALLBACK EnumCb(const void*, void*){ return TRUE; }
int main(){
  HMODULE h=LoadLibraryA("dinput8.dll"); char p[MAX_PATH]={}; GetModuleFileNameA(h,p,MAX_PATH);
  printf("LoadLibrary dinput8 -> %p (%s)\n",(void*)h,p);
  PFN fn=(PFN)GetProcAddress(h,"DirectInput8Create"); void* di=0;
  HRESULT hr=fn?fn(GetModuleHandleA(0),0x0800,IID_IDirectInput8A_,&di,0):E_FAIL;
  printf("DirectInput8Create -> 0x%08lx di=%p\n",(unsigned long)hr,di);
  if(di){ void** vt=*(void***)di; typedef HRESULT (WINAPI *PE)(void*,DWORD,BOOL (CALLBACK*)(const void*,void*),void*,DWORD);
    HRESULT h2=((PE)vt[4])(di,4,EnumCb,0,1); printf("EnumDevices -> 0x%08lx\n",(unsigned long)h2); }
  Sleep(1500); // let the proxy's hook thread install hooks
  HMODULE xi=LoadLibraryA("xinput1_4.dll"); if(!xi) xi=LoadLibraryA("xinput1_3.dll");
  g_xgs=xi?(PGS)GetProcAddress(xi,"XInputGetState"):0; printf("xinput module %p GetState %p\n",(void*)xi,(void*)g_xgs);
  WNDCLASSA wc={}; wc.lpfnWndProc=CountProc; wc.hInstance=GetModuleHandleA(0); wc.lpszClassName="FakeCastle"; RegisterClassA(&wc);
  HWND w=CreateWindowExA(0,"FakeCastle","Fake Castle Crashers",WS_OVERLAPPEDWINDOW|WS_VISIBLE,0,0,816,639,0,0,wc.hInstance,0);
  SetForegroundWindow(w);
  IDirect3D9* d3d=Direct3DCreate9(D3D_SDK_VERSION); if(!d3d){printf("no d3d9\n");return 2;} D3DPRESENT_PARAMETERS pp={}; pp.Windowed=TRUE; pp.SwapEffect=D3DSWAPEFFECT_DISCARD; pp.BackBufferFormat=D3DFMT_X8R8G8B8; pp.BackBufferWidth=800; pp.BackBufferHeight=600; pp.hDeviceWindow=w;
  IDirect3DDevice9* dev=0; hr=d3d->CreateDevice(0,D3DDEVTYPE_HAL,w,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev);
  printf("game CreateDevice -> 0x%08lx\n",(unsigned long)hr); if(!dev) return 1;
  for(int i=0;i<330;i++){ g_frame=i; MSG m; while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}
    PollX(i);
    if(i==20)Key(VK_F7,false); if(i==22)Key(VK_F7,true);
    if(i==30)Key(VK_RETURN,false); if(i==32)Key(VK_RETURN,true);         // P2 bot ON
    if(i==40)Key(VK_UP,false); if(i==42)Key(VK_UP,true);                 // -> Test (wraps)
    // (v0.4.1: Test row is last while Diagnostics is ON, so one Up from P2 wraps to it)
    if(i==60)Key(VK_RIGHT,false); if(i==62)Key(VK_RIGHT,true);           // Tap A once
    if(i==64)Key(VK_RIGHT,false); if(i==66)Key(VK_RIGHT,true);           // Tap A every 2s
    if(i==70)Key(VK_RETURN,false); if(i==72)Key(VK_RETURN,true);         // run
    if(i==100){ dev->Reset(&pp); }
    if(i==200)Key(VK_F7,false); if(i==202)Key(VK_F7,true);               // close menu
    if(i==205)Key('A',false); if(i==207)Key('A',true);                   // inside grace: blocked
    if(i==260)Key('A',false); if(i==262)Key('A',true);                   // after grace: reaches the game
    dev->Clear(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(40,90,40),1,0); dev->BeginScene(); dev->EndScene();
    if(i==150) SaveBmp(dev,"menu.bmp",800,600);
    dev->Present(0,0,0,0); Sleep(16); }
  if(GetAsyncKeyState(VK_F7)&0x8000) printf("F7 stuck?\n");
  dev->Release(); d3d->Release(); printf("done\n"); return 0; }
