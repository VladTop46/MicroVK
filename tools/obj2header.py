#!/usr/bin/env python3
"""Convert OBJ v/vt/vn and polygon faces to a normalized, indexed C++ mesh."""
import argparse, math
from pathlib import Path

def convert(src):
    p=[]; uv=[]; normals=[]; vertices=[]; indices=[]; cache={}
    def index(s, seq):
        i=int(s); j=i-1 if i>0 else len(seq)+i
        if i==0 or not 0<=j<len(seq): raise ValueError('OBJ index out of bounds')
        return j
    for line in src.splitlines():
        a=line.split('#',1)[0].split()
        if not a: continue
        tag,*v=a
        if tag=='v': p.append(tuple(map(float,v[:3])))
        elif tag=='vt': uv.append(tuple(map(float,v[:2])))
        elif tag=='vn': normals.append(tuple(map(float,v[:3])))
        elif tag=='f':
            if len(v)<3: raise ValueError('Face needs 3 vertices')
            face=[]
            for token in v:
                x=(token.split('/')+['',''])[:3]
                face.append((index(x[0],p),index(x[1],uv) if x[1] else None,index(x[2],normals) if x[2] else None))
            for k in range(1,len(face)-1):
                tri=[face[0],face[k],face[k+1]]
                a,b,c=[p[t[0]] for t in tri]; u=[b[i]-a[i] for i in range(3)]; w=[c[i]-a[i] for i in range(3)]
                n=(u[1]*w[2]-u[2]*w[1],u[2]*w[0]-u[0]*w[2],u[0]*w[1]-u[1]*w[0]); length=math.sqrt(sum(t*t for t in n)); n=tuple(t/length for t in n) if length else (0,0,1)
                for pi,ti,ni in tri:
                    key=(pi,ti,ni if ni is not None else n)
                    if key not in cache:
                        cache[key]=len(vertices); vertices.append((p[pi],uv[ti] if ti is not None else (0,0),normals[ni] if ni is not None else n))
                    indices.append(cache[key])
    if not vertices or len(vertices)>65536: raise ValueError('Mesh requires 1..65536 vertices')
    lo=[min(v[0][i] for v in vertices) for i in range(3)]; hi=[max(v[0][i] for v in vertices) for i in range(3)]; scale=2/max(max(b-a for a,b in zip(lo,hi)),1e-9)
    def f(x):
        if not math.isfinite(x): raise ValueError('Nonfinite coordinate')
        return f'{x:.8e}f'
    rows=[]
    for pos,t,n in vertices:
        q=[(pos[i]-(lo[i]+hi[i])/2)*scale for i in range(3)]
        rows.append('  {{'+','.join(map(f,q))+',1.f},{1,1,1},{'+','.join(map(f,t))+'},{'+','.join(map(f,n))+'}},')
    return '#pragma once\n#include "microvk.hpp"\nstatic const mvk::Vertex modelVertices[]={\n'+'\n'.join(rows)+'\n};\nstatic const uint16_t modelIndices[]={\n'+',\n'.join(','.join(map(str,indices[i:i+24])) for i in range(0,len(indices),24))+'\n};\nstatic constexpr size_t modelVertexCount=sizeof(modelVertices)/sizeof(*modelVertices);\nstatic constexpr size_t modelIndexCount=sizeof(modelIndices)/sizeof(*modelIndices);\n'
if __name__=='__main__':
    ap=argparse.ArgumentParser(); ap.add_argument('input');ap.add_argument('output');a=ap.parse_args();Path(a.output).write_text(convert(Path(a.input).read_text()))
