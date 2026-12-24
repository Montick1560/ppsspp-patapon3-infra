import pathlib as p,sys,subprocess as sp,concurrent.futures as cf,os
os.chdir(p.Path(__file__).resolve().parent)
rt=p.Path(sys.argv[1]).resolve()
src=rt/'src'
p3=rt.parent/'games/patapon3/runtime'
from stage import stage
out=stage(rt)
files=[src/'net'/(s+'.cpp') for s in 'infra_client infra_stats link_stats direct_link turn stun_auth direct_path direct_crypto stun secure_random infra_protocol relay_conn relay_protocol np2_rooms np2_structs p2p_stream online_ident'.split()]
files += [src/'hle'/('psp_hle_'+s+'.cpp') for s in ['np','inet']]
files += [out/'np2.cpp',rt/'third_party/monocypher/monocypher.c',p.Path('bridge.cpp')]
files += [p3/(s+'.cpp') for s in ('p3_presence','p3_presence_text','p3_achievements')]
def compile_one(f):
    obj=out/(f.stem+'.o')
    c=f.suffix=='.c'
    sp.run(['clang' if c else 'clang++','-std=c11' if c else '-std=c++17','-O2',f'-ffile-prefix-map={rt.parents[2]}=.','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-Ishim','-I'+str(p3),'-I'+str(rt/'include'),'-I'+str(rt/'third_party/nlohmann'),'-I'+str(rt/'third_party/monocypher'),'-c',f,'-o',obj],check=True)
    return obj
with cf.ThreadPoolExecutor(3) as pool:
    objects=list(pool.map(compile_one,files[::-1]))
sp.run(['clang++','-shared',*objects,'-o','../Lab/MontickInfra.dll','-lws2_32','-lbcrypt','-lwinhttp','-liphlpapi','-static'],check=True)
