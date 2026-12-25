/* Experimental PowerShell-style shell. This is an independent native
 * interpreter, with a deliberately small object pipeline and cmdlet set.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

enum { MAXOBJ=1024, MAXSTR=256, MAXARGS=32, MAXVARS=4 };
enum { FILEOBJ, STRINGOBJ, NUMBEROBJ, SUMMARYOBJ };
enum { NAME=1, LENGTH=2, DIRECTORY=4, FULLNAME=8, ALL=15 };
typedef struct {
    int type, mask, directory;
    long number;
    char name[MAXSTR], path[MAXSTR];
} Object;
typedef struct { Object v[MAXOBJ]; int n; } List;
typedef struct { char name[32]; List data; } Variable;
static List lists[2];
static Variable vars[MAXVARS];
static int nvars;

static int eq(const char *a, const char *b) {
    while (*a && *b && tolower((unsigned char)*a)==tolower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}
static int copy(char *dst, const char *src, int cap) {
    if ((int)strlen(src)>=cap) return 0;
    strcpy(dst,src); return 1;
}
static int fail(const char *msg) { printf("psh: %s\n",msg); return 0; }
static Object *append(List *l, int type) {
    if (l->n==MAXOBJ) { fail("object limit reached"); return 0; }
    Object *o=&l->v[l->n++]; memset(o,0,sizeof(*o)); o->type=type; o->mask=ALL; return o;
}
static int pathjoin(char *out, const char *dir, const char *name) {
    int n=strlen(dir), m=strlen(name), slash=n && dir[n-1]!='/';
    if (n+slash+m>=MAXSTR) return 0;
    strcpy(out,dir); if (slash) strcat(out,"/"); strcat(out,name); return 1;
}
static int fileobj(List *l, const char *path, const char *name, struct stat *st) {
    Object *o=append(l,FILEOBJ);
    if (!o || !copy(o->name,name,MAXSTR) || !copy(o->path,path,MAXSTR)) return fail("path too long");
    o->directory=S_ISDIR(st->st_mode); o->number=st->st_size; return 1;
}
static int children(List *l, const char *path) {
    struct stat st;
    if (stat(path,&st)<0) return fail("path not found");
    if (!S_ISDIR(st.st_mode)) {
        const char *name=strrchr(path,'/');
        return fileobj(l,path,name?name+1:path,&st);
    }
    DIR *d=opendir(path);
    if (!d) return fail("cannot open directory");
    struct dirent *e; int ok=1;
    while ((e=readdir(d))) {
        char full[MAXSTR];
        if (eq(e->d_name,".") || eq(e->d_name,"..")) continue;
        if (!pathjoin(full,path,e->d_name)) { ok=fail("path too long"); break; }
        if (stat(full,&st)==0 && !fileobj(l,full,e->d_name,&st)) { ok=0; break; }
    }
    closedir(d); return ok;
}
static int content(List *l, const char *path) {
    FILE *f=fopen(path,"r"); char buf[MAXSTR]; int ok=1;
    if (!f) return fail("cannot open file");
    while (fgets(buf,sizeof(buf),f)) {
        int n=strlen(buf);
        while (n && (buf[n-1]=='\n' || buf[n-1]=='\r')) buf[--n]=0;
        Object *o=append(l,STRINGOBJ);
        if (!o) { ok=0; break; }
        strcpy(o->name,buf);
    }
    fclose(f); return ok;
}
static int prop(const char *s) {
    if (eq(s,"Name")) return NAME;
    if (eq(s,"Length")) return LENGTH;
    if (eq(s,"IsDirectory") || eq(s,"PSIsContainer")) return DIRECTORY;
    if (eq(s,"FullName")) return FULLNAME;
    return 0;
}
static const char *strprop(const Object *o, int p) {
    if (p==NAME) return o->name;
    if (p==FULLNAME) return o->path;
    return "";
}
static long numprop(const Object *o, int p) {
    if (p==DIRECTORY) return o->directory;
    if (p==LENGTH) return o->type==STRINGOBJ?(long)strlen(o->name):o->number;
    return o->number;
}
static void show(const Object *o) {
    if (o->type==STRINGOBJ) { puts(o->name); return; }
    if (o->type==NUMBEROBJ) { printf("%ld\n",o->number); return; }
    if (o->type==SUMMARYOBJ) { printf("Count: %ld  Sum: %ld\n",o->number,(long)atol(o->name)); return; }
    if (o->mask & NAME) printf("Name=%s ",o->name);
    if (o->mask & LENGTH) printf("Length=%ld ",o->number);
    if (o->mask & DIRECTORY) printf("IsDirectory=%s ",o->directory?"True":"False");
    if (o->mask & FULLNAME) printf("FullName=%s ",o->path);
    putchar('\n');
}
/* Tokenize in place, keeping quoted arguments together and treating braces
 * as separate tokens. The caller has already separated pipeline stages. */
static int tokenize(char *s, char **a) {
    int n=0;
    while (*s) {
        while (isspace((unsigned char)*s)) s++;
        if (!*s || *s=='#') break;
        if (n==MAXARGS) return -1;
        if (*s=='\'' || *s=='"') {
            char q=*s++; a[n++]=s;
            while (*s && *s!=q) s++;
            if (!*s) return -1;
            *s++=0;
        } else if (*s=='{' || *s=='}') {
            /* Braces are optional around a Where/ForEach expression. */
            s++;
        } else {
            a[n++]=s;
            while (*s && !isspace((unsigned char)*s) && *s!='{' && *s!='}') s++;
            if (*s=='{' || *s=='}') { *s++=0; }
            else if (*s) *s++=0;
        }
    }
    return n;
}
static int compare(const Object *o, int p, const char *operator, const char *value) {
    int cmp;
    if (p==NAME || p==FULLNAME) cmp=strcmp(strprop(o,p),value);
    else {
        long a=numprop(o,p), b=eq(value,"$true")?1:eq(value,"$false")?0:atol(value);
        cmp=a<b?-1:a>b?1:0;
    }
    if (eq(operator,"-eq")) return cmp==0;
    if (eq(operator,"-ne")) return cmp!=0;
    if (eq(operator,"-gt")) return cmp>0;
    if (eq(operator,"-ge")) return cmp>=0;
    if (eq(operator,"-lt")) return cmp<0;
    if (eq(operator,"-le")) return cmp<=0;
    return 0;
}
static int order(const Object *a, const Object *b, int p) {
    if (p==NAME || p==FULLNAME) return strcmp(strprop(a,p),strprop(b,p));
    long x=numprop(a,p), y=numprop(b,p); return x<y?-1:x>y?1:0;
}
static int variable(const char *s) {
    for (int i=0;i<nvars;i++) if (eq(vars[i].name,s)) return i;
    return -1;
}
static int stage(List *in, List *out, int first, int n, char **a) {
    out->n=0;
    const char *cmd=a[0];
    if (first && cmd[0]=='$') {
        int v=variable(cmd+1);
        if (v<0 || n!=1) return fail("unknown variable");
        *out=vars[v].data; return 1;
    }
    if (eq(cmd,"Get-ChildItem") || eq(cmd,"dir") || eq(cmd,"ls") || eq(cmd,"gci")) {
        if (!first || n>2) return fail("Get-ChildItem expects one optional path");
        char cwd[MAXSTR]; const char *p=n==2?a[1]:".";
        if (eq(p,".")) { if (!getcwd(cwd,sizeof(cwd))) return fail("cannot get location"); p=cwd; }
        return children(out,p);
    }
    if (eq(cmd,"Get-Content") || eq(cmd,"gc")) {
        if (!first || n!=2) return fail("Get-Content expects a path");
        return content(out,a[1]);
    }
    if (eq(cmd,"Get-Location") || eq(cmd,"pwd")) {
        if (!first || n!=1) return fail("Get-Location takes no arguments");
        Object *o=append(out,STRINGOBJ);
        return o && (getcwd(o->name,sizeof(o->name)) || fail("cannot get location"));
    }
    if (eq(cmd,"Set-Location") || eq(cmd,"cd")) {
        if (!first || n!=2) return fail("Set-Location expects a path");
        return chdir(a[1])==0 || fail("cannot change location");
    }
    if (eq(cmd,"Write-Output") || eq(cmd,"echo")) {
        if (!first) { *out=*in; return 1; }
        for (int i=1;i<n;i++) { Object *o=append(out,STRINGOBJ); if (!o) return 0; strcpy(o->name,a[i]); }
        return 1;
    }
    if (eq(cmd,"Get-Command")) {
        static const char *names[]={"Get-ChildItem","Get-Content","Get-Location","Set-Location",
            "Write-Output","Where-Object","Select-Object","Sort-Object","Measure-Object","ForEach-Object","Get-Command"};
        if (!first) return fail("Get-Command must start a pipeline");
        for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) {
            Object *o=append(out,STRINGOBJ); if (!o) return 0; strcpy(o->name,names[i]);
        }
        return 1;
    }
    if (first) return fail("unknown command or missing pipeline input");
    if (eq(cmd,"Where-Object") || eq(cmd,"?")) {
        int p=0, offset=1;
        if (n==4) { const char *s=a[1]; if (!strncmp(s,"$_.",3)) s+=3; p=prop(s); }
        if (!p || n!=4) return fail("Where-Object expects property operator value");
        const char *ops[]={"-eq","-ne","-gt","-ge","-lt","-le"}; int valid=0;
        for (int i=0;i<6;i++) if (eq(a[offset+1],ops[i])) valid=1;
        if (!valid) return fail("unknown comparison");
        for (int i=0;i<in->n;i++) if (compare(&in->v[i],p,a[2],a[3])) out->v[out->n++]=in->v[i];
        return 1;
    }
    if (eq(cmd,"Select-Object") || eq(cmd,"select")) {
        int p=ALL, count=in->n;
        if (n==3 && eq(a[1],"-First")) { count=atoi(a[2]); if (count<0) return fail("invalid count"); }
        else if (n==2) { p=prop(a[1]); if (!p) return fail("unknown property"); }
        else if (n!=1) return fail("Select-Object expects property or -First count");
        for (int i=0;i<in->n && i<count;i++) {
            out->v[out->n]=in->v[i]; out->v[out->n++].mask=p;
        }
        return 1;
    }
    if (eq(cmd,"Sort-Object") || eq(cmd,"sort")) {
        int p=(n==2 || (n==3 && eq(a[2],"-Descending")))?prop(a[1]):0;
        int direction=n==3?-1:1;
        if (!p) return fail("Sort-Object expects a property and optional -Descending");
        *out=*in;
        for (int i=1;i<out->n;i++) {
            Object v=out->v[i]; int j=i;
            while (j && direction*order(&v,&out->v[j-1],p)<0) { out->v[j]=out->v[j-1]; j--; }
            out->v[j]=v;
        }
        return 1;
    }
    if (eq(cmd,"Measure-Object")) {
        if (n!=1 && !(n==3 && eq(a[1],"-Property") && eq(a[2],"Length")) &&
            !(n==4 && eq(a[1],"-Property") && eq(a[2],"Length") && eq(a[3],"-Sum")))
            return fail("Measure-Object supports -Property Length -Sum");
        Object *o=append(out,SUMMARYOBJ); long sum=0;
        for (int i=0;i<in->n;i++) sum+=numprop(&in->v[i],LENGTH);
        o->number=in->n; sprintf(o->name,"%ld",sum); return 1;
    }
    if (eq(cmd,"ForEach-Object") || eq(cmd,"%")) {
        if (n!=2 || strncmp(a[1],"$_.",3)) return fail("ForEach-Object expects $_.Property");
        int p=prop(a[1]+3); if (!p) return fail("unknown property");
        for (int i=0;i<in->n;i++) {
            Object *o=append(out,(p==NAME || p==FULLNAME)?STRINGOBJ:NUMBEROBJ);
            if (!o) return 0;
            if (o->type==STRINGOBJ) strcpy(o->name,strprop(&in->v[i],p));
            else o->number=numprop(&in->v[i],p);
        }
        return 1;
    }
    return fail("unknown pipeline command");
}

static int pipeline(char *s) {
    char *parts[16]; int count=0, quote=0;
    parts[count++]=s;
    for (char *p=s;*p;p++) {
        if (quote) { if (*p==quote) quote=0; }
        else if (*p=='\'' || *p=='"') quote=*p;
        else if (*p=='#') { *p=0; break; }
        else if (*p=='|') {
            if (count==16) return fail("pipeline too long");
            *p=0; parts[count++]=p+1;
        }
    }
    if (quote) return fail("unterminated quote");
    int save=-1; char *a[MAXARGS];
    lists[0].n=lists[1].n=0;
    for (int i=0;i<count;i++) {
        char *part=parts[i];
        while (isspace((unsigned char)*part)) part++;
        if (i==0 && *part=='$') {
            char *e=part+1;
            while (isalnum((unsigned char)*e) || *e=='_') e++;
            char *v=e; while (isspace((unsigned char)*v)) v++;
            if (*v=='=') {
                *e=0; save=variable(part+1);
                if (save<0) {
                    if (nvars==MAXVARS || !copy(vars[nvars].name,part+1,32)) return fail("variable limit reached");
                    save=nvars++;
                }
                part=v+1;
            }
        }
        int n=tokenize(part,a);
        if (n<0) return fail("invalid arguments");
        if (!n) return count==1?1:fail("empty pipeline stage");
        if (!stage(&lists[i%2],&lists[(i+1)%2],i==0,n,a)) return 0;
    }
    List *result=&lists[count%2];
    if (save>=0) vars[save].data=*result;
    else for (int i=0;i<result->n;i++) show(&result->v[i]);
    return 1;
}
int main(int argc, char **argv) {
    FILE *f=stdin; char buf[1024]; int status=0;
    if (argc>1 && eq(argv[1],"-Command")) {
        buf[0]=0;
        for (int i=2;i<argc;i++) {
            if (strlen(buf)+strlen(argv[i])+2>=sizeof(buf)) return fail("command too long")?0:1;
            if (i>2) strcat(buf," "); strcat(buf,argv[i]);
        }
        return pipeline(buf)?0:1;
    }
    if (argc>1) {
        const char *path=eq(argv[1],"-File") && argc>2?argv[2]:argv[1];
        f=fopen(path,"r"); if (!f) { fail("cannot open script"); return 1; }
    } else puts("Gemini PSH preview (PowerShell-style). Type exit to quit.");
    while (1) {
        if (f==stdin) { char cwd[MAXSTR]; printf("PS %s> ",getcwd(cwd,sizeof(cwd))?cwd:"?"); }
        if (!fgets(buf,sizeof(buf),f)) break;
        if (eq(buf,"exit\n") || eq(buf,"exit")) break;
        if (!pipeline(buf)) status=1;
    }
    if (f!=stdin) fclose(f);
    return status;
}
