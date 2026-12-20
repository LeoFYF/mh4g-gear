import subprocess
from pathlib import Path as P
import build_game as bg
compile_base=bg.compile_library
def extend(args,out,program_id,modes):
    src=P(out)/'src'
    if '0xabc3b6dbu' not in (src/'table.c').read_text().lower():
        raise SystemExit("该版本不支持装备箱幻化，已保留旧库")
    assert '6bd9fa60683642cb' in (src/'game_version.c').read_text()
    for i,pc in enumerate(['002ec1d4','00b5bbb4','00acfb84','0099ce78','005d0178','00ade220','00acf458','002ec48c','00a75720','0057a870','00588e74','00a8c478','00a66354','002ef458','009d5c60']):
        path=src/('f'+pc[:4]+'0000.c')
        s=path.read_text()
        key=f'void f_{pc}(RCtx *ctx) {{'
        assert s.count(key)==1
        # The existing frame and object implementations still include Gear's normal callbacks.
        if f'wardrobe_orig_{pc}' in s:continue
        s=s.replace(key,f'''extern void wardrobe_call(int,RCtx*,RFunc);
static void wardrobe_orig_{pc}(RCtx*);
{key} wardrobe_call({i},ctx,wardrobe_orig_{pc}); }}
static void wardrobe_orig_{pc}(RCtx *ctx) {{''')
        path.write_text(s,newline='\n')
    bridge='''#include "recomp.h"
extern void *dlopen(const char*,int);
extern void *dlsym(void*,const char*);
typedef void (*Dispatch)(int,RCtx*,RFunc);
static Dispatch dispatch;
void wardrobe_call(int i,RCtx* c,RFunc original){
    static int tried;
    if(i==5&&!tried){
        tried=1;
        void *h=dlopen("libwardrobe.so",2|4); /* RTLD_NOW | RTLD_NOLOAD */
        if(h) dispatch=(Dispatch)dlsym(h,"wardrobe_v4");
    }
    if(dispatch)dispatch(i,c,original);else original(c);
}
'''
    path=src/'wardrobe_call.c'
    if not path.exists() or path.read_text()!=bridge:
        path.write_text(bridge,newline='\n')
    link=bg.rbuild.android_link_flags
    def flags(cc,d,name):
        result=link(cc,d,name)
        if not bg.rbuild.is_zig(cc):return result+['-ldl']
        # Same standalone linker stub as v64's libc and libm, for on-device Zig.
        stub=P(d)/'android-stubs'
        dl=stub/'libdl.so'
        subprocess.run([cc,*bg.rbuild.android_target_flags(cc),'-shared','-nostdlib','-Wl,-soname,libdl.so',str(stub/'empty.c'),'-o',str(dl)],check=True)
        return result+[str(dl)]
    bg.rbuild.android_link_flags=flags
    bg.rbuild.ANDROID_IMPORTS=bg.rbuild.ANDROID_IMPORTS|{'dlopen','dlsym'}
    try:
        return compile_base(args,out,program_id,modes)
    finally:
        bg.rbuild.android_link_flags=link
bg.compile_library=extend
