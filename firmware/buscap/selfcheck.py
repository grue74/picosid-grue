"""Check the output of buscap's self-test (key t): python selfcheck.py <log>.

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""
import sys
w=[];rd=[]
for line in open(sys.argv[1]):
    t=line.split()
    if not t or t[0]=='#': continue
    if t[0]=='r': rd.append(tuple(map(int,t[1:4])))
    else: w.append(tuple(map(int,t[:3])))
bad=0
for i,(d,r,v) in enumerate(w):
    exp=(7 if i==0 or i%10!=0 else 14, i%25, i&255)
    if i==0: exp=(d,)+exp[1:]   # the first delta counts from power-up
    if (d,r,v)!=exp:
        bad+=1
        if bad<5: print('write',i,(d,r,v),'expected',exp)
badr=sum(1 for (d,r,v) in rd if (d,r)!=(3,25))
print(len(w),'writes,',bad,'wrong;',len(rd),'reads,',badr,'wrong')
