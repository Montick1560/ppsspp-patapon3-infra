from pathlib import Path
import re,sys
h=Path(sys.argv[1])/'src/hle'
s=''.join((h/('psp_hle_'+i+'.cpp')).read_text(encoding='utf8') for i in ['np_matching2','np','inet'])
names=re.findall(r'psp_hle_register\("(sce\w+)"',s)
nids=re.findall(r'\{(0x\w+), "sce\w+"',s)
assert len(nids)>25 and len(names)>15
Path("Montick/targets.inl").write_text("static const u32 ids[]={"+','.join(nids)+"};\nstatic const char *names[]={"+','.join('"'+n+'"' for n in names)+"};\n")
