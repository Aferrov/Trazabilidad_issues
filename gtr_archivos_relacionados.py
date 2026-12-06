from __future__ import annotations
import argparse
import csv
import json
import re
import shutil
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

TAG = 'GTR-RELATED-FILES-2026-v1'
HEAD_INSERT = '''    // GTR-RELATED-FILES-2026-v1
    struct GTRRelatedFile {
        std::string path, sha, tier;
        long long timestamp;
    };
    std::map<std::string, std::vector<GTRRelatedFile> > gtrRelatedFiles;
    bool gtrFilesTab = true;
    int gtrFilesScroll = 0;
    void gtrLoadRelatedFiles(const std::string& csvPath);
    void gtrDrawRelatedFileHighlights();
'''

CXX_HELPERS = r'''
// GTR-RELATED-FILES-2026-v1
// Lectura CSV basica con comillas dobles escapadas.
static std::vector<std::string> gtrReadCsvRow(const std::string& line) {
    std::vector<std::string> items;
    std::string field;
    bool quoted=false;
    for(size_t i=0;i<line.size();++i) {
        const char ch=line[i];
        if(ch=='"') {
            if(quoted && i+1<line.size() && line[i+1]=='"') { field+='"'; ++i; }
            else quoted=!quoted;
        } else if(ch==',' && !quoted) {
            items.push_back(field); field.clear();
        } else if(ch!='\r') field+=ch;
    }
    items.push_back(field);
    return items;
}

static std::string gtrNormalizedPath(std::string p) {
    while(!p.empty() && p[0]=='/') p.erase(0,1);
    for(size_t i=0; i<p.size(); ++i) if(p[i]=='\\') p[i]='/';
    return p;
}

void Gource::gtrLoadRelatedFiles(const std::string& csvPath) {
    gtrRelatedFiles.clear();
    std::ifstream file(csvPath.c_str());
    if(!file.is_open()) {
        printf("[GTR] Sin archivo de relaciones: %s\n",csvPath.c_str());
        return;
    }
    std::string line;
    if(!std::getline(file,line)) return;
    int loaded=0;
    while(std::getline(file,line)) {
        if(line.empty()) continue;
        std::vector<std::string> c=gtrReadCsvRow(line);
        if(c.size()<7) continue;
        GTRRelatedFile r;
        const std::string issuePath=gtrNormalizedPath(c[0]);
        r.path=gtrNormalizedPath(c[3]);
        r.sha=c[2];
        r.tier=c[4];
        r.timestamp=std::atoll(c[6].c_str());
        if(issuePath.empty() || r.path.empty() || r.timestamp<=0) continue;
        gtrRelatedFiles[issuePath].push_back(r);
        ++loaded;
    }
    printf("[GTR] %d relaciones issue-archivo cargadas\n",loaded);
}

void Gource::gtrDrawRelatedFileHighlights() {
    if(!gtrFilesTab || !selectedFile || gGourceSettings.hide_files) return;
    const std::string issuePath=gtrNormalizedPath(selectedFile->fullpath);
    if(issuePath.size()<6 || issuePath.substr(issuePath.size()-6)!=".issue") return;
    std::map<std::string,std::vector<GTRRelatedFile> >::const_iterator it=gtrRelatedFiles.find(issuePath);
    if(it==gtrRelatedFiles.end()) return;
    const long long now=!commitqueue.empty() ? (long long)currtime : (long long)lasttime;
    const vec2 from=selectedFile->getAbsolutePos();
    std::set<std::string> seen;
    int highlighted=0;
    int lines=0;
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    for(size_t i=0;i<it->second.size();++i) {
        const GTRRelatedFile& r=it->second[i];
        if(r.timestamp>now || !seen.insert(r.path).second) continue;
        std::map<std::string,RFile*>::const_iterator f=files.find("/"+r.path);
        if(f==files.end()) f=files.find(r.path);
        if(f==files.end() || !f->second || f->second->isHidden()) continue;
        const vec2 to=f->second->getAbsolutePos();
        if(lines<12) {
            glColor4f(0.957f,0.855f,0.533f,0.35f);
            glLineWidth(1.15f);
            glBegin(GL_LINES);
            glVertex3f(from.x,from.y,0.09f);
            glVertex3f(to.x,to.y,0.09f);
            glEnd();
            ++lines;
        }
        glColor4f(0.957f,0.855f,0.533f,0.95f);
        glLineWidth(2.1f);
        const float radius=gGourceFileDiameter*0.9f;
        glBegin(GL_LINE_LOOP);
        for(int n=0;n<32;++n) {
            float a=6.2831853f*(float)n/32.0f;
            glVertex3f(to.x+radius*cosf(a),to.y+radius*sinf(a),0.1f);
        }
        glEnd();
        if(++highlighted>=60) break;
    }
    glPopAttrib();
}
'''

# Insert inside Gource::drawTraceIssuePanel() immediately after the file-extension guard,
# to avoid changing its original commit view or Gantt layout.
DETAIL_BLOCK = r'''
    // GTR-RELATED-FILES-2026-v1: F9 alterna archivos / commits.
    if(gtrFilesTab) {
        const float pw=(float)std::min(390,display.width/3);
        const float xx=display.width-pw+20.0f;
        const float yy=91.0f;
        const std::string issuePath=gtrNormalizedPath(selectedFile->fullpath);
        std::map<std::string,std::vector<GTRRelatedFile> >::const_iterator it=gtrRelatedFiles.find(issuePath);
        font.setColour(vec4(0.92f,0.95f,0.99f,1.0f));
        font.print(xx,yy,"%s","ARCHIVOS RELACIONADOS CON EL ISSUE");
        font.print(display.width-86.0f,yy,"%s","[Cerrar]");
        std::string name=issuePath.substr(issuePath.find_last_of('/')==std::string::npos ? 0 : issuePath.find_last_of('/')+1);
        font.setColour(vec4(0.957f,0.855f,0.533f,1.0f));
        font.print(xx,yy+32.0f,"%s",name.c_str());
        const long long now=!commitqueue.empty() ? (long long)currtime : (long long)lasttime;
        std::map<std::string,int> unique;  // ruta -> cantidad de commits enlazados ya ocurridos
        if(it!=gtrRelatedFiles.end()) {
            for(size_t k=0;k<it->second.size();++k) {
                const GTRRelatedFile& f=it->second[k];
                if(f.timestamp<=now) unique[f.path]++;
            }
        }
        const int total=(int)unique.size();
        const int capacity=5;
        gtrFilesScroll=std::max(0,std::min(gtrFilesScroll,std::max(0,total-capacity)));
        font.setColour(vec4(0.9f,0.93f,0.96f,1.0f));
        font.print(xx,yy+67.0f,"Archivos: %d (hasta esta fecha)",total);
        int idx=0,shown=0;
        for(std::map<std::string,int>::const_iterator f=unique.begin();f!=unique.end();++f,++idx) {
            if(idx<gtrFilesScroll) continue;
            if(shown>=capacity) break;
            const std::string::size_type slash=f->first.find_last_of('/');
            std::string shortName=f->first;
            if(shortName.size()>35) shortName="..."+shortName.substr(shortName.size()-32);
            font.setColour(vec4(0.78f,0.84f,0.94f,1.0f));
            font.print(xx,yy+103.0f+shown*27.0f,"%s",shortName.c_str());
            font.setColour(vec4(0.957f,0.855f,0.533f,1.0f));
            font.print(display.width-56.0f,yy+103.0f+shown*27.0f,"x%d",f->second);
            ++shown;
        }
        font.setColour(vec4(0.72f,0.78f,0.86f,1.0f));
        if(!total) font.print(xx,yy+113.0f,"%s","Sin archivos vinculados hasta ahora");
        font.print(xx,yy+247.0f,"%d-%d / %d | F9: commits | Shift+PgUp/PgDn",
            total?gtrFilesScroll+1:0,gtrFilesScroll+shown,total);
        font.setColour(vec4(1.0f));
        return;
    }
'''

KEY_BLOCK = r'''
    // GTR-RELATED-FILES-2026-v1: F9 cambia el detalle; Shift+PgUp/PgDn recorre archivos.
    if(e->type==SDL_KEYDOWN) {
        if(e->keysym.sym==SDLK_F9) {
            gtrFilesTab=!gtrFilesTab;
            gtrFilesScroll=0;
            return;
        }
        if(gtrFilesTab && (e->keysym.mod & KMOD_SHIFT)) {
            if(e->keysym.sym==SDLK_PAGEUP) {
                gtrFilesScroll=std::max(0,gtrFilesScroll-5);
                return;
            }
            if(e->keysym.sym==SDLK_PAGEDOWN) {
                gtrFilesScroll+=5;
                return;
            }
        }
    }
'''

def exportar(repo: str, root: Path):
    base = root / 'out' / repo
    commit_file = root / 'data' / repo / 'commits.json'
    issues_log = base / 'issues.log'
    links_file = base / 'links.csv'
    for p in (commit_file,issues_log,links_file):
        if not p.is_file():
            raise FileNotFoundError('Falta %s. Ejecuta las etapas gitlog, link y transform del repositorio.' % p)
    commits = json.loads(commit_file.read_text(encoding='utf-8'))['commits']
    by_sha={c['sha']:c for c in commits}
    issue_paths={}
    ipat=re.compile(r'(?:^|/)(BUG|FEATURE|FEAT|ISSUE)_(\d+)\.issue$',re.I)
    for line in issues_log.read_text(encoding='utf-8-sig').splitlines():
        p=line.split('|',4)
        if len(p)<4: continue
        path=p[3].lstrip('/')
        m=ipat.search(path)
        if m: issue_paths[int(m.group(2))]=path
    with links_file.open(newline='',encoding='utf-8-sig') as f:
        links=list(csv.DictReader(f))
    outrows=[]
    seen=set()
    unresolved=[]
    for l in links:
        issue_num=int(l['issue'])
        ipath=issue_paths.get(issue_num)
        if not ipath: unresolved.append(('issue',issue_num)); continue
        c=by_sha.get(l['sha'])
        if not c: unresolved.append(('sha',l['sha']));continue
        # Si se vinculo un merge, los cambios de sus commits incorporados
        # tambien son relevantes. Conservamos el SHA de enlace y su fecha real.
        source_commits = [c]
        if c.get('merged'):
            source_commits.extend(by_sha[sha] for sha in c['merged'] if sha in by_sha)
        for sc in source_commits:
            for action, filepath in sc.get('files',[]):
                filepath=str(filepath).replace('\\','/').lstrip('/')
                if not filepath or filepath.endswith('.issue'): continue
                key=(ipath,l['sha'],filepath)
                if key in seen: continue
                seen.add(key)
                outrows.append(dict(issue_path=ipath,issue=issue_num,sha=l['sha'],
                                    file_path=filepath,tier=l['tier'],score=l.get('score',''),
                                    commit_ts=int(sc['ts']),action=action))
    if unresolved:
        raise ValueError('Se encontraron %d referencias sin correspondencia, ejemplo %r.\n'
                         'No se exporto nada para evitar relaciones inconsistentes.'%(len(unresolved),unresolved[:3]))
    outrows.sort(key=lambda r:(r['issue_path'],r['file_path'],int(r['commit_ts']),r['sha']))
    output=base/'issue_files.csv'
    with output.open('w',newline='',encoding='utf-8') as f:
        w=csv.DictWriter(f,fieldnames=('issue_path','issue','sha','file_path','tier','score','commit_ts','action'))
        w.writeheader(); w.writerows(outrows)
    counts=defaultdict(set)
    for r in outrows: counts[r['issue_path']].add(r['file_path'])
    print('[OK] %d asociaciones issue-commit-archivo; %d issues con archivos; %d rutas de archivo distintas' %
          (len(outrows),len(counts),len({r['file_path'] for r in outrows})))
    print('[OK] '+str(output))
    return output

def method_span(text, name, rtype='void'):
    patt=rf'(?m)^\s*{rtype}\s+Gource::{re.escape(name)}\s*\([^)]*\)\s*\{{'
    ms=list(re.finditer(patt,text))
    if len(ms)!=1: raise RuntimeError(f'No localice exactamente una definicion de Gource::{name}(): {len(ms)}')
    m=ms[0];opening=text.find('{',m.start(),m.end());depth=0
    for i in range(opening,len(text)):
        if text[i]=='{':depth+=1
        elif text[i]=='}':
            depth-=1
            if depth==0:return m.start(),i+1
    raise RuntimeError(f'Llaves incompletas en {name}')

def insert_in_detail(block):
    # Insertar despues de una guarda de extension .issue; en version inicial la
    # condicion aparece como una linea seguida de 'return;'. No cambiamos esa guarda.
    p=re.compile(r'(if\s*\(\s*path\.size\(\)\s*<\s*6.*?\)\s*return\s*;)',re.S)
    ms=list(p.finditer(block))
    if not ms: raise RuntimeError('El detalle seleccionado no conserva la guarda de .issue esperada; no se modifico C++.')
    pos=ms[-1].end()
    return block[:pos]+'\n'+DETAIL_BLOCK+block[pos:]

def integrar(src: Path, apply: bool):
    cppfile=src/'gource.cpp'; hfile=src/'gource.h'
    for f in (cppfile,hfile):
        if not f.is_file(): raise FileNotFoundError('No existe '+str(f))
    cpp=cppfile.read_text(encoding='utf-8-sig')
    h=hfile.read_text(encoding='utf-8-sig')
    if TAG in cpp or TAG in h:
        raise RuntimeError('La integracion ya fue aplicada: no vuelvas a ejecutarla sobre estos archivos.')
    for name in ('drawGrowingIssues','drawTraceIssuePanel','drawActiveIssuesGantt'):
        if f'void Gource::{name}()' not in cpp:
            raise RuntimeError(f'No encontre {name}; este parche esta hecho para tu version con Gantt.')
    if 'void drawGrowingIssues();' not in h:
        raise RuntimeError('Falta declaracion drawGrowingIssues(); en gource.h')
    if 'SDLK_F9' in cpp:
        raise RuntimeError('F9 ya esta asignada a otra funcion; no se cambiara su comportamiento.')

    # 1) Cabecera dentro de class Gource.
    h=h.replace('void drawGrowingIssues();','void drawGrowingIssues();\n'+HEAD_INSERT,1)
    # 2) Cargar el sidecar del mismo repo configurado para trace_metadata.csv.
    pat=re.compile(r'loadTraceMetadata\s*\(\s*"([^"\n]*[/\\])trace_metadata\.csv"\s*\)\s*;')
    matches=list(pat.finditer(cpp))
    if len(matches)!=1:
        raise RuntimeError('No encontre llamada unica a loadTraceMetadata(".../trace_metadata.csv") en constructor; '
                           'revisa la ruta antes de aplicar.')
    m=matches[0]
    extra=m.group(0)+'\n    gtrLoadRelatedFiles("'+m.group(1)+'issue_files.csv");'
    cpp=cpp[:m.start()]+extra+cpp[m.end():]

    # 3) Funciones auxiliares justo antes de drawTraceIssuePanel().
    point='void Gource::drawTraceIssuePanel()'
    if cpp.count(point)!=1: raise RuntimeError('No encontre lugar unico de insercion para funciones auxiliares.')
    cpp=cpp.replace(point,CXX_HELPERS+'\n'+point,1)

    # 4) Nueva vista de archivos en el mismo panel, sin mover el Gantt.
    a,b=method_span(cpp,'drawTraceIssuePanel')
    cpp=cpp[:a]+insert_in_detail(cpp[a:b])+cpp[b:]

    # 5) Resaltado justo despues del halo existente (mismo espacio de coordenadas).
    matches=list(re.finditer(r'(?m)^(\s*)drawGrowingIssues\(\);\s*$',cpp))
    if len(matches)!=1: raise RuntimeError('No encontre llamada unica a drawGrowingIssues() en Gource::draw().')
    m=matches[0]
    cpp=cpp[:m.end()]+'\n'+m.group(1)+'gtrDrawRelatedFileHighlights();'+cpp[m.end():]

    # 6) Tecla F9 y paginacion de archivos antes de cualquier PageUp/Pagedown.
    a,b=method_span(cpp,'keyPress')
    section=cpp[a:b]
    guard=re.search(r'if\s*\(e->type\s*==\s*SDL_KEYUP\)\s*return\s*;',section)
    if guard is None: raise RuntimeError('No encontre la guarda SDL_KEYUP de keyPress().')
    section=section[:guard.end()]+'\n'+KEY_BLOCK+section[guard.end():]
    cpp=cpp[:a]+section+cpp[b:]
    for inc in ('#include <set>', '#include <cstdlib>'):
        if inc not in cpp:
            cpp=cpp.replace('#include "gource.h"','#include "gource.h"\n'+inc,1)
    if not apply:
        print('[VALIDACION] Codigo identificado, sin modificar C++.')
        print('[VALIDACION] Se agregaran F9, panel de archivos y resaltado de archivos vinculados.')
        print('[VALIDACION] Los CSV deben estar en la misma carpeta que trace_metadata.csv.')
        return
    for f in (cppfile,hfile):
        backup=f.with_name(f.name+'.bak_antes_archivos_relacionados')
        if backup.exists(): raise RuntimeError('Ya existe backup '+str(backup)+'. No se sobrescribira.')
    for f in (cppfile,hfile): shutil.copy2(f,f.with_name(f.name+'.bak_antes_archivos_relacionados'))
    # La escritura tiene lugar solo despues de pasar todas las validaciones.
    cppfile.write_text(cpp,encoding='utf-8')
    hfile.write_text(h,encoding='utf-8')
    print('[OK] C++ integrado, backups .bak_antes_archivos_relacionados')

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    sub=ap.add_subparsers(dest='command',required=True)
    ex=sub.add_parser('exportar',help='Generar issue_files.csv desde los enlaces y el historial Git')
    ex.add_argument('repo',help='clave de repos.toml: jetuml, realm_java, etc.')
    ex.add_argument('--root',type=Path,default=Path(__file__).resolve().parent)
    inst=sub.add_parser('integrar',help='Validar o aplicar la capa grafica C++')
    inst.add_argument('--src',type=Path,default=None)
    inst.add_argument('--aplicar',action='store_true')
    args=ap.parse_args()
    if args.command=='exportar': exportar(args.repo,args.root.resolve())
    else:
        base=Path(__file__).resolve().parent
        downloads=base.parent if base.name.lower()=='gource' else base
        src=args.src or (downloads/'GourceTrace'/'Gource'/'src')
        integrar(src.resolve(),args.aplicar)

if __name__=='__main__':
    try:main()
    except (ValueError,RuntimeError,FileNotFoundError) as exc:
        print('[ERROR] '+str(exc),file=sys.stderr)
        sys.exit(1)
