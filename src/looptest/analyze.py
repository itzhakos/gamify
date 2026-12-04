import sys,struct,math
d=open(sys.argv[1],'rb').read()
ch=struct.unpack_from('<H',d,22)[0]; rate=struct.unpack_from('<I',d,24)[0]
n=(len(d)-44)//(4*ch)
s=struct.unpack_from('<%df'%(n*ch),d,44)
l=s[0::ch]; r=s[1::ch] if ch>1 else l
thr=max(abs(x) for x in l)*0.05 if n else 0
act=[i for i,x in enumerate(l) if abs(x)>thr]
if not act: print("silent"); sys.exit()
a,b=act[0],act[-1]
# zero-crossing periods inside the active region (interpolated)
zc=[]
for i in range(a+1,b):
    if l[i-1]<0<=l[i]: zc.append(i-1+(-l[i-1])/(l[i]-l[i-1]))
per=[zc[i+1]-zc[i] for i in range(len(zc)-1)]
if per:
    per_s=sorted(per); med=per_s[len(per_s)//2]
    bad=[(round(zc[i]/rate,3),round(p,2)) for i,p in enumerate(per) if abs(p-med)>0.02*med+0.6]
    print("active %.3f..%.3f s (%.3f s), peak L %.5f R %.5f, tone %.1f Hz, periods %d, glitches %d %s"%(a/rate,b/rate,(b-a)/rate,max(abs(x) for x in l),max(abs(x) for x in r),rate/med,len(per),len(bad),bad[:6]))
