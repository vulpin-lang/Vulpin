#define _POSIX_C_SOURCE 200809L
/*
 * Vulpin 1.1.1 — portable C interpreter preview.
 *
 * Implements the documented README syntax (functions, collections, control
 * flow, imports, input, errors, plugins, and Vasm compatibility operations)
 * while retaining the added deferred callable-object feature. This is a C11
 * interpreter; shell commands and Vasm raw syscalls remain host-dependent.
 */
#include "vulpin/colors.h"
#include "vulpin/version.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <io.h>
#else
#  include <dirent.h>
#  include <sys/stat.h>
#  include <sys/types.h>
#  include <time.h>
#  include <unistd.h>
#endif

#define VULPIN_MAX_CALL_DEPTH 256
#define VULPIN_MAX_PROGRAMS 128
#define VULPIN_MAX_ARGS 64
#define VULPIN_MAX_LINE 1024 * 1024

typedef struct Value Value;
typedef struct ListObj ListObj;
typedef struct DictObj DictObj;
typedef struct Program Program;
typedef struct Function Function;
typedef struct Env Env;
typedef struct Parser Parser;

typedef enum {
    V_NONE = 0, V_BOOL, V_NUMBER, V_STRING, V_LIST, V_DICT, V_SET,
    V_CALLABLE, V_FUNCTION, V_BUILTIN, V_MODULE
} ValueType;

struct Value {
    ValueType type;
    double number;
    int integral;
    char *text;             /* STRING/CALLABLE/BUILTIN/MODULE */
    ListObj *list;
    DictObj *dict;
    Function *function;
};

struct ListObj {
    size_t refs, count, capacity;
    Value *items;
};

typedef struct { char *key; Value value; } DictEntry;
struct DictObj {
    size_t refs, count, capacity;
    DictEntry *items;
};

typedef struct { char *name; Value value; } Variable;
struct Env {
    Variable *vars;
    size_t count, capacity;
    Env *parent;
};

typedef struct {
    char *name;
    char **args;
    size_t arg_count;
    Program *program;
    size_t body_start, body_end;
} FunctionDef;

typedef struct {
    char *name;
    Function *function;
} FunctionBinding;

struct Function {
    FunctionDef def;
};

struct Program {
    char *path;
    char **lines;
    unsigned long *line_numbers;
    size_t line_count, line_capacity;
    unsigned char *function_skip;
    size_t *function_end;
    FunctionDef *defs;
    size_t def_count, def_capacity;
    int prepared;
    char *module_name;
};

struct Parser {
    const char *cursor;
    char error[512];
    Program *program;
    unsigned long line_number;
};

typedef enum { FLOW_NORMAL=0, FLOW_RETURN, FLOW_QUIT, FLOW_JUMP, FLOW_ERROR } FlowCode;
typedef struct { FlowCode code; Value value; char *label; size_t next_index; int has_next; } Flow;

typedef struct { Value *items; size_t count, capacity; } ValueArray;

typedef struct { char *name; Value value; } StackItem;

static Env g_globals = { NULL, 0, 0, NULL };
static Env *g_env = &g_globals;
static FunctionBinding *g_bindings = NULL;
static size_t g_binding_count = 0, g_binding_capacity = 0;
static Program *g_programs[VULPIN_MAX_PROGRAMS];
static size_t g_program_count = 0;
static int g_should_quit = 0;
static int g_call_depth = 0;
static int g_suppress_errors = 0;
static int g_debug = 0;
static char g_runtime_error[1024] = "";
static int g_cmp_flag = 0;
static int g_zero_flag = 0;
static StackItem g_vasm_stack[1024];
static size_t g_vasm_stack_count = 0;
static unsigned int g_random_state = 0;

void vulpin_print_version(FILE *stream);

static char *dup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n); p[n] = '\0'; return p;
}
static char *dup_s(const char *s) { return dup_n(s ? s : "", strlen(s ? s : "")); }
static int append_char(char **b, size_t *n, size_t *cap, char c) {
    if (*n + 1 >= *cap) {
        size_t nc = *cap ? *cap * 2 : 64;
        if (nc < *cap || nc > SIZE_MAX / 2) return 0;
        char *q = (char *)realloc(*b, nc); if (!q) return 0;
        *b = q; *cap = nc;
    }
    (*b)[(*n)++] = c; (*b)[*n] = '\0'; return 1;
}
static char *trim_left(char *s) { while (*s && isspace((unsigned char)*s)) ++s; return s; }
static void trim_right(char *s) { size_t n=strlen(s); while (n && isspace((unsigned char)s[n-1])) s[--n]='\0'; }
static int ident_start(char c) { return isalpha((unsigned char)c) || c == '_'; }
static int ident_char(char c) { return isalnum((unsigned char)c) || c == '_'; }
static int starts_word(const char *s, const char *w) {
    size_t n = strlen(w);
    return strncmp(s, w, n) == 0 && !ident_char(s[n]);
}

static Value v_none(void) { Value v; memset(&v,0,sizeof(v)); v.type=V_NONE; return v; }
static Value v_num(double n, int integral) { Value v=v_none(); v.type=V_NUMBER; v.number=n; v.integral=integral; return v; }
static Value v_bool(int b) { Value v=v_none(); v.type=V_BOOL; v.number=b?1.0:0.0; v.integral=1; return v; }
static Value v_text(ValueType t, const char *s) { Value v=v_none(); v.type=t; v.text=dup_s(s); if (!v.text) v.type=V_NONE; return v; }
static ListObj *list_new(void) { ListObj *l=(ListObj *)calloc(1,sizeof(*l)); if(l) l->refs=1; return l; }
static DictObj *dict_new(void) { DictObj *d=(DictObj *)calloc(1,sizeof(*d)); if(d) d->refs=1; return d; }
static void value_free(Value *v);
static Value value_clone(const Value *src) {
    Value v=v_none(); if(!src) return v;
    v=*src;
    if (src->text && (src->type==V_STRING || src->type==V_CALLABLE || src->type==V_BUILTIN || src->type==V_MODULE)) {
        v.text=dup_s(src->text); if(!v.text) return v_none();
    }
    if (src->list) ++v.list->refs;
    if (src->dict) ++v.dict->refs;
    return v;
}
static void value_free(Value *v) {
    size_t i; if(!v) return;
    if (v->type==V_STRING || v->type==V_CALLABLE || v->type==V_BUILTIN || v->type==V_MODULE) free(v->text);
    if (v->list && --v->list->refs==0) {
        for(i=0;i<v->list->count;i++) value_free(&v->list->items[i]);
        free(v->list->items); free(v->list);
    }
    if (v->dict && --v->dict->refs==0) {
        for(i=0;i<v->dict->count;i++) { free(v->dict->items[i].key); value_free(&v->dict->items[i].value); }
        free(v->dict->items); free(v->dict);
    }
    memset(v,0,sizeof(*v)); v->type=V_NONE;
}
static int list_push(ListObj *l, const Value *value) {
    if(l->count==l->capacity) {
        size_t nc=l->capacity?l->capacity*2:8;
        if(nc<l->capacity || nc>SIZE_MAX/sizeof(Value)) return 0;
        Value *q=(Value *)realloc(l->items,nc*sizeof(Value)); if(!q) return 0;
        l->items=q; l->capacity=nc;
    }
    l->items[l->count]=value_clone(value); if(value && value->type!=V_NONE && l->items[l->count].type==V_NONE) return 0;
    l->count++; return 1;
}
static long env_find_local(Env *e, const char *name) {
    size_t i; if(!e) return -1;
    for(i=0;i<e->count;i++) if(strcmp(e->vars[i].name,name)==0) return (long)i;
    return -1;
}
static Value *env_get(const char *name) {
    Env *e; for(e=g_env;e;e=e->parent) { long i=env_find_local(e,name); if(i>=0) return &e->vars[i].value; }
    return NULL;
}
static int env_set_in(Env *e,const char *name,const Value *value) {
    long ix=env_find_local(e,name); Value cp=value_clone(value);
    if(value && value->type!=V_NONE && cp.type==V_NONE) return 0;
    if(ix>=0) { value_free(&e->vars[ix].value); e->vars[ix].value=cp; return 1; }
    if(e->count==e->capacity) { size_t nc=e->capacity?e->capacity*2:16; Variable *q=(Variable *)realloc(e->vars,nc*sizeof(Variable)); if(!q){value_free(&cp);return 0;} e->vars=q;e->capacity=nc; }
    e->vars[e->count].name=dup_s(name); if(!e->vars[e->count].name){value_free(&cp);return 0;}
    e->vars[e->count].value=cp;e->count++;return 1;
}
static int env_set(const char *name,const Value *v) { return env_set_in(g_env,name,v); }
static int env_set_global(const char *name,const Value *v) { return env_set_in(&g_globals,name,v); }
static int env_delete(const char *name) {
    Env *e; size_t j;
    for(e=g_env;e;e=e->parent){long ix=env_find_local(e,name); if(ix>=0){free(e->vars[ix].name);value_free(&e->vars[ix].value);for(j=(size_t)ix;j+1<e->count;j++)e->vars[j]=e->vars[j+1];e->count--;return 1;}}
    return 0;
}
static void env_destroy(Env *e) { size_t i; if(!e)return;for(i=0;i<e->count;i++){free(e->vars[i].name);value_free(&e->vars[i].value);}free(e->vars);e->vars=NULL;e->count=e->capacity=0; }

static char *number_string(const Value *v) {
    char b[96]; if(v && v->type==V_BOOL) return dup_s(v->number?"True":"False");
    if(!v) return dup_s("None");
    (void)snprintf(b,sizeof(b),"%.15g",v->number); return dup_s(b);
}
static char *value_string(const Value *v);
static int append_text(char **out,size_t *len,size_t *cap,const char *s) {
    size_t n=strlen(s); if(n>SIZE_MAX-*len-1)return 0;
    while(*len+n+1>*cap){size_t nc=*cap?*cap*2:64;if(nc<*cap)return 0;*cap=nc;char*q=(char*)realloc(*out,nc);if(!q)return 0;*out=q;}
    memcpy(*out+*len,s,n);*len+=n;(*out)[*len]='\0';return 1;
}
static char *value_repr(const Value *v);
static char *value_string(const Value *v) {
    if(!v) return dup_s("None");
    if(v->type==V_STRING) return dup_s(v->text?v->text:"");
    if(v->type==V_NUMBER || v->type==V_BOOL) return number_string(v);
    if(v->type==V_CALLABLE) return dup_s("<callable>");
    if(v->type==V_FUNCTION) return dup_s("<function>");
    if(v->type==V_MODULE) return dup_s(v->text?v->text:"<module>");
    if(v->type==V_BUILTIN) return dup_s("<builtin>");
    return value_repr(v);
}
static char *value_repr(const Value *v) {
    char *out=NULL; size_t len=0,cap=0,i; char tmp[64];
    if(!v) return dup_s("None");
    switch(v->type){
      case V_NONE:return dup_s("None");
      case V_BOOL:return dup_s(v->number?"True":"False");
      case V_NUMBER:return number_string(v);
      case V_STRING:{ char *q=dup_s("'"); if(!q)return NULL; out=q;len=1;cap=2;for(i=0;v->text&&v->text[i];i++){char c=v->text[i];if(c=='\''||c=='\\'){if(!append_char(&out,&len,&cap,'\\'))goto bad;}if(c=='\n'){if(!append_text(&out,&len,&cap,"\\n"))goto bad;}else if(!append_char(&out,&len,&cap,c))goto bad;}if(!append_char(&out,&len,&cap,'\''))goto bad;return out;}
      case V_LIST:case V_SET:{ if(!append_char(&out,&len,&cap,'{'+0))goto bad; out[0]= (v->type==V_LIST?'[':'{'); for(i=0;v->list&&i<v->list->count;i++){char *r=value_repr(&v->list->items[i]);if(i&&!append_text(&out,&len,&cap,", ")){free(r);goto bad;}if(!append_text(&out,&len,&cap,r?r:"None")){free(r);goto bad;}free(r);}if(!append_char(&out,&len,&cap,v->type==V_LIST?']':'}'))goto bad;return out;}
      case V_DICT:{if(!append_char(&out,&len,&cap,'{'))goto bad;for(i=0;v->dict&&i<v->dict->count;i++){char *k=value_repr(&(Value){.type=V_STRING,.text=v->dict->items[i].key});char *r=value_repr(&v->dict->items[i].value);if(i&&!append_text(&out,&len,&cap,", ")){free(k);free(r);goto bad;}if(!append_text(&out,&len,&cap,k?k:"''")||!append_text(&out,&len,&cap,": ")||!append_text(&out,&len,&cap,r?r:"None")){free(k);free(r);goto bad;}free(k);free(r);}if(!append_char(&out,&len,&cap,'}'))goto bad;return out;}
      case V_CALLABLE:return dup_s("<callable>");case V_FUNCTION:return dup_s("<function>");case V_BUILTIN:return dup_s("<builtin>");case V_MODULE:(void)snprintf(tmp,sizeof(tmp),"<module %s>",v->text?v->text:"");return dup_s(tmp);
    }
    return dup_s("None");
bad: free(out);return NULL;
}
static void diagnostic_at(Program *p,unsigned long line,VulpinStyle style,const char *fmt,...) {
    va_list ap; char msg[1024]; va_start(ap,fmt);vsnprintf(msg,sizeof(msg),fmt,ap);va_end(ap);
    if (style == VULPIN_STYLE_ERROR) {
        (void)snprintf(g_runtime_error, sizeof(g_runtime_error), "%s", msg);
        if (g_suppress_errors) return;
    }
    if(p && p->path && line) fprintf(stderr,"%s:%lu: ",p->path,line);
    vulpin_diagnostic(stderr,style,"%s",msg);
}
static Flow flow_make(FlowCode code) { Flow f;memset(&f,0,sizeof(f));f.code=code;f.value=v_none();return f; }
static Flow flow_return(Value v) { Flow f=flow_make(FLOW_RETURN);f.value=v;return f; }
static Flow flow_jump(const char *label) { Flow f=flow_make(FLOW_JUMP);f.label=dup_s(label);return f; }
static Flow flow_skip_to(Flow f,size_t next) { if(f.code==FLOW_NORMAL){f.next_index=next;f.has_next=1;}return f; }
static void flow_free(Flow *f) { if(!f)return;value_free(&f->value);free(f->label);f->label=NULL; }
static Flow runtime_error(Program *p,unsigned long line,const char *msg) {
    (void)snprintf(g_runtime_error,sizeof(g_runtime_error),"%s",msg?msg:"runtime error");
    if(!g_suppress_errors) diagnostic_at(p,line,VULPIN_STYLE_ERROR,"%s",g_runtime_error);
    return flow_make(FLOW_ERROR);
}

static Function *find_function(const char *name) {
    size_t i;for(i=0;i<g_binding_count;i++)if(strcmp(g_bindings[i].name,name)==0)return g_bindings[i].function;return NULL;
}
static int bind_function(const char *name,Function *fn) {
    size_t i;for(i=0;i<g_binding_count;i++)if(strcmp(g_bindings[i].name,name)==0){g_bindings[i].function=fn;return 1;}
    if(g_binding_count==g_binding_capacity){size_t nc=g_binding_capacity?g_binding_capacity*2:32;FunctionBinding*q=(FunctionBinding*)realloc(g_bindings,nc*sizeof(*q));if(!q)return 0;g_bindings=q;g_binding_capacity=nc;}
    g_bindings[g_binding_count].name=dup_s(name);if(!g_bindings[g_binding_count].name)return 0;g_bindings[g_binding_count].function=fn;g_binding_count++;return 1;
}
static int builtin_name(const char *name) {
    static const char *const n[]={"len","push","pop","keys","values","math.floor","math.ceil","math.sqrt","math.abs","math.pow","math.max","math.min","random.randint","random.random","os.system","os","o","str","int","float","type","range","exit"};
    size_t i;for(i=0;i<sizeof(n)/sizeof(n[0]);i++)if(strcmp(name,n[i])==0)return 1;return 0;
}
static int module_name(const char *name) { return strcmp(name,"os")==0||strcmp(name,"math")==0||strcmp(name,"random")==0||strcmp(name,"sys")==0; }
static Value lookup_identifier(Parser *p,const char *name) {
    Value *v=env_get(name); Value out; Function *fn;
    if(v)return value_clone(v);
    fn=find_function(name);if(fn){out=v_none();out.type=V_FUNCTION;out.function=fn;return out;}
    if(module_name(name)){return v_text(V_MODULE,name);}
    if(builtin_name(name)){return v_text(V_BUILTIN,name);}
    if(strcmp(name,"True")==0||strcmp(name,"true")==0)return v_bool(1);
    if(strcmp(name,"False")==0||strcmp(name,"false")==0)return v_bool(0);
    if(strcmp(name,"None")==0||strcmp(name,"null")==0)return v_none();
    {char msg[512];snprintf(msg,sizeof(msg),"unknown variable '%s'",name);if(p->error[0]=='\0')snprintf(p->error,sizeof(p->error),"%s",msg);}
    return v_none();
}

static int read_string_literal(Parser *p,char **out) {
    char q; int triple=0,closed=0,escaped=0; char *b=NULL;size_t n=0,cap=0;
    if(*p->cursor!='\''&&*p->cursor!='"'){if(!p->error[0])snprintf(p->error,sizeof(p->error),"expected a string literal");return 0;}
    q=*p->cursor++;
    if(p->cursor[0]==q&&p->cursor[1]==q){triple=1;p->cursor+=2;}
    while(*p->cursor){
        if(!escaped && triple && p->cursor[0]==q&&p->cursor[1]==q&&p->cursor[2]==q){p->cursor+=3;closed=1;break;}
        if(!escaped && !triple && *p->cursor==q){p->cursor++;closed=1;break;}
        char c=*p->cursor++;
        if(escaped){switch(c){case 'n':c='\n';break;case 'r':c='\r';break;case 't':c='\t';break;case '\\':c='\\';break;case '\'':c='\'';break;case '"':c='"';break;default:if(!append_char(&b,&n,&cap,'\\'))goto oom;break;}escaped=0;if(!append_char(&b,&n,&cap,c))goto oom;continue;}
        if(c=='\\'){escaped=1;continue;}
        if(!append_char(&b,&n,&cap,c))goto oom;
    }
    if(escaped&&!append_char(&b,&n,&cap,'\\'))goto oom;
    if(!closed){free(b);if(!p->error[0])snprintf(p->error,sizeof(p->error),"unterminated string literal");return 0;}
    if(!b)b=dup_s("");if(!b)goto oom_final;*out=b;return 1;
oom:
    free(b);
oom_final:
    if(!p->error[0])snprintf(p->error,sizeof(p->error),"out of memory reading string");return 0;
}
static void skip_ws(Parser *p) { while(*p->cursor && isspace((unsigned char)*p->cursor))p->cursor++; }
static int parse_expr(Parser *p,int min_prec,Value *out);
static Flow exec_range(Program *p,size_t start,size_t end);
static Value eval_function(Function *fn,Value *args,size_t argc,Parser *caller);
static int eval_builtin(const char *name,Value *args,size_t argc,Value *out,Parser *p);

static int is_truthy(const Value *v) {
    if(!v||v->type==V_NONE)return 0;
    if(v->type==V_BOOL||v->type==V_NUMBER)return v->number!=0.0;
    if(v->type==V_STRING)return v->text&&v->text[0];
    if(v->type==V_LIST||v->type==V_SET)return v->list&&v->list->count>0;
    if(v->type==V_DICT)return v->dict&&v->dict->count>0;
    return 1;
}
static int dict_set(DictObj *d,const char *key,const Value *value) {
    size_t i;for(i=0;i<d->count;i++)if(strcmp(d->items[i].key,key)==0){value_free(&d->items[i].value);d->items[i].value=value_clone(value);return 1;}
    if(d->count==d->capacity){size_t nc=d->capacity?d->capacity*2:8;DictEntry*q=(DictEntry*)realloc(d->items,nc*sizeof(*q));if(!q)return 0;d->items=q;d->capacity=nc;}
    d->items[d->count].key=dup_s(key);if(!d->items[d->count].key)return 0;d->items[d->count].value=value_clone(value);if(value&&value->type!=V_NONE&&d->items[d->count].value.type==V_NONE){free(d->items[d->count].key);return 0;}d->count++;return 1;
}
static long dict_find(DictObj *d,const char *key){size_t i;for(i=0;d&&i<d->count;i++)if(strcmp(d->items[i].key,key)==0)return(long)i;return -1;}
static int value_equal(const Value *a,const Value *b) {
    char *as,*bs;int eq=0;
    if(a->type==V_NUMBER||a->type==V_BOOL){if(b->type==V_NUMBER||b->type==V_BOOL)return a->number==b->number;return 0;}
    if(a->type!=b->type)return 0;
    if(a->type==V_NONE)return 1;
    if(a->type==V_STRING)return strcmp(a->text?a->text:"",b->text?b->text:"")==0;
    as=value_repr(a);bs=value_repr(b);if(as&&bs)eq=strcmp(as,bs)==0;free(as);free(bs);return eq;
}
static int list_contains(ListObj *l,const Value *v){size_t i;for(i=0;l&&i<l->count;i++)if(value_equal(&l->items[i],v))return 1;return 0;}
static Value value_index(const Value *container,const Value *index,Parser *p) {
    Value out=v_none(); long ix; char *key;
    if(container->type==V_LIST||container->type==V_SET){
        if(index->type!=V_NUMBER){snprintf(p->error,sizeof(p->error),"list index must be an integer");return out;}
        ix=(long)index->number;if(ix<0&&container->list)ix+=(long)container->list->count;
        if(!container->list||ix<0||(size_t)ix>=container->list->count){snprintf(p->error,sizeof(p->error),"list index out of range");return out;}return value_clone(&container->list->items[ix]);
    }
    if(container->type==V_STRING){
        size_t n=strlen(container->text?container->text:"");if(index->type!=V_NUMBER){snprintf(p->error,sizeof(p->error),"string index must be an integer");return out;}ix=(long)index->number;if(ix<0)ix+=(long)n;if(ix<0||(size_t)ix>=n){snprintf(p->error,sizeof(p->error),"string index out of range");return out;}return v_text(V_STRING,(char[]){container->text[ix],0});
    }
    if(container->type==V_DICT){key=value_string(index);if(!key){snprintf(p->error,sizeof(p->error),"out of memory indexing dict");return out;}long at=dict_find(container->dict,key);free(key);if(at<0){snprintf(p->error,sizeof(p->error),"dictionary key not found");return out;}return value_clone(&container->dict->items[at].value);}
    snprintf(p->error,sizeof(p->error),"value is not indexable");return out;
}
static int set_index_value(Value *container,const Value *index,const Value *value,Parser *p) {
    long ix;char *key;
    if(container->type==V_LIST){if(index->type!=V_NUMBER){snprintf(p->error,sizeof(p->error),"list index must be an integer");return 0;}ix=(long)index->number;if(ix<0)ix+=(long)container->list->count;if(ix<0||(size_t)ix>=container->list->count){snprintf(p->error,sizeof(p->error),"list index out of range");return 0;}value_free(&container->list->items[ix]);container->list->items[ix]=value_clone(value);return 1;}
    if(container->type==V_DICT){key=value_string(index);if(!key){snprintf(p->error,sizeof(p->error),"out of memory indexing dict");return 0;}int ok=dict_set(container->dict,key,value);free(key);if(!ok)snprintf(p->error,sizeof(p->error),"out of memory updating dict");return ok;}
    snprintf(p->error,sizeof(p->error),"indexed assignment requires a list or dict");return 0;
}
static int parse_identifier_text(Parser *p,char **out) {
    const char *s;skip_ws(p);if(*p->cursor=='$')p->cursor++;
    if(!ident_start(*p->cursor))return 0;s=p->cursor++;while(ident_char(*p->cursor))p->cursor++;*out=dup_n(s,(size_t)(p->cursor-s));return *out!=NULL;
}
static int parse_args(Parser *p,Value **args,size_t *argc) {
    Value *a=NULL;size_t n=0,cap=0;skip_ws(p);
    if(*p->cursor==')'){p->cursor++;*args=NULL;*argc=0;return 1;}
    for(;;){Value v=v_none();if(!parse_expr(p,1,&v)){for(size_t i=0;i<n;i++)value_free(&a[i]);free(a);return 0;}if(n==cap){size_t nc=cap?cap*2:4;Value*q=(Value*)realloc(a,nc*sizeof(Value));if(!q){value_free(&v);for(size_t i=0;i<n;i++)value_free(&a[i]);free(a);snprintf(p->error,sizeof(p->error),"out of memory parsing arguments");return 0;}a=q;cap=nc;}a[n++]=v;skip_ws(p);if(*p->cursor==','){p->cursor++;continue;}if(*p->cursor==')'){p->cursor++;break;}for(size_t i=0;i<n;i++)value_free(&a[i]);free(a);snprintf(p->error,sizeof(p->error),"expected ',' or ')' in arguments");return 0;}
    *args=a;*argc=n;return 1;
}

static Value module_property(const Value *base,const char *prop,Parser *p) {
    char full[512];Value out=v_none();
    if(strcmp(base->text,"os")==0&&strcmp(prop,"name")==0)return v_text(V_STRING,
#ifdef _WIN32
      "nt"
#else
      "posix"
#endif
    );
    snprintf(full,sizeof(full),"%s.%s",base->text?base->text:"",prop);
    Function *fn=find_function(full);if(fn){out.type=V_FUNCTION;out.function=fn;return out;}
    if(builtin_name(full))return v_text(V_BUILTIN,full);
    if(strcmp(base->text,"sys")==0&&strcmp(prop,"platform")==0)return v_text(V_STRING,
#ifdef _WIN32
      "win32"
#elif defined(__APPLE__)
      "darwin"
#else
      "linux"
#endif
    );
    snprintf(p->error,sizeof(p->error),"module '%s' has no member '%s'",base->text,prop);return out;
}
static Value property_value(Value *base,const char *prop,Parser *p) {
    if(base->type==V_MODULE)return module_property(base,prop,p);
    if(base->type==V_STRING){const char *src=base->text?base->text:"";size_t n=strlen(src),i;char *buf=dup_s(src);if(!buf){snprintf(p->error,sizeof(p->error),"out of memory applying string shortcut");return v_none();}
        if(strcmp(prop,"U")==0){for(i=0;i<n;i++)buf[i]=(char)toupper((unsigned char)buf[i]);}
        else if(strcmp(prop,"L")==0){for(i=0;i<n;i++)buf[i]=(char)tolower((unsigned char)buf[i]);}
        else if(strcmp(prop,"S")==0){size_t st=0,en=n;while(st<en&&isspace((unsigned char)buf[st]))st++;while(en>st&&isspace((unsigned char)buf[en-1]))en--;memmove(buf,buf+st,en-st);buf[en-st]='\0';}
        else if(strcmp(prop,"C")==0){for(i=0;i<n;i++)buf[i]=(char)(i==0?toupper((unsigned char)buf[i]):tolower((unsigned char)buf[i]));}
        else if(strcmp(prop,"T")==0){int first=1;for(i=0;i<n;i++){if(first){buf[i]=(char)toupper((unsigned char)buf[i]);first=0;}else buf[i]=(char)tolower((unsigned char)buf[i]);if(isspace((unsigned char)buf[i]))first=1;}}
        else {free(buf);snprintf(p->error,sizeof(p->error),"unknown string shortcut '.%s'",prop);return v_none();}
        Value v=v_text(V_STRING,buf);free(buf);return v;
    }
    if((base->type==V_LIST||base->type==V_SET)&&strcmp(prop,"length")==0)return v_num((double)(base->list?base->list->count:0),1);
    if(base->type==V_DICT&&strcmp(prop,"length")==0)return v_num((double)(base->dict?base->dict->count:0),1);
    snprintf(p->error,sizeof(p->error),"value has no property '%s'",prop);return v_none();
}
static int call_value(Value *callee,Value *args,size_t argc,Value *out,Parser *p) {
    size_t i;*out=v_none();
    if(callee->type==V_FUNCTION){*out=eval_function(callee->function,args,argc,p);return p->error[0]=='\0';}
    if(callee->type==V_BUILTIN)return eval_builtin(callee->text,args,argc,out,p);
    if(callee->type==V_MODULE && strcmp(callee->text,"os")==0)return eval_builtin("os.system",args,argc,out,p);
    if(callee->type==V_CALLABLE){if(argc){snprintf(p->error,sizeof(p->error),"shell callable objects do not take arguments");return 0;}int status=system(callee->text?callee->text:"");if(status==-1){snprintf(p->error,sizeof(p->error),"could not start shell command: %s",strerror(errno));return 0;}*out=v_num((double)status,1);return 1;}
    (void)i;snprintf(p->error,sizeof(p->error),"value is not callable");return 0;
}

static int parse_primary(Parser *p,Value *out) {
    char *s=NULL,*id=NULL,*end=NULL;double d;skip_ws(p);*out=v_none();
    if(!*p->cursor){snprintf(p->error,sizeof(p->error),"expected an expression");return 0;}
    /* Callable object literal: lowercase o"command" or o("command"). */
    if(p->cursor[0]=='o' && (p->cursor[1]=='\''||p->cursor[1]=='"'||p->cursor[1]=='(')){
        p->cursor++;skip_ws(p);int paren=0;if(*p->cursor=='('){paren=1;p->cursor++;skip_ws(p);}
        if(*p->cursor!='\''&&*p->cursor!='"'){snprintf(p->error,sizeof(p->error),"o(...) expects a quoted shell command");return 0;}
        if(!read_string_literal(p,&s))return 0;skip_ws(p);if(paren){if(*p->cursor!=')'){free(s);snprintf(p->error,sizeof(p->error),"expected ')' after callable command");return 0;}p->cursor++;}
        *out=v_text(V_CALLABLE,s);free(s);if(out->type==V_NONE){snprintf(p->error,sizeof(p->error),"out of memory creating callable object");return 0;}return 1;
    }
    if(*p->cursor=='\''||*p->cursor=='"'){if(!read_string_literal(p,&s))return 0;*out=v_text(V_STRING,s);free(s);return out->type!=V_NONE;}
    if(isdigit((unsigned char)*p->cursor)||(*p->cursor=='.'&&isdigit((unsigned char)p->cursor[1]))){errno=0;d=strtod(p->cursor,&end);if(end==p->cursor||errno==ERANGE){snprintf(p->error,sizeof(p->error),"invalid numeric literal");return 0;}int integral=1;for(const char*q=p->cursor;q<end;q++)if(*q=='.'||*q=='e'||*q=='E'){integral=0;break;}p->cursor=end;*out=v_num(d,integral);return 1;}
    if(*p->cursor=='('){p->cursor++;if(!parse_expr(p,1,out))return 0;skip_ws(p);if(*p->cursor!=')'){value_free(out);snprintf(p->error,sizeof(p->error),"expected ')' after expression");return 0;}p->cursor++;return 1;}
    if(*p->cursor=='['){p->cursor++;ListObj*l=list_new();if(!l){snprintf(p->error,sizeof(p->error),"out of memory creating list");return 0;}skip_ws(p);while(*p->cursor!=']') {Value item=v_none();if(!parse_expr(p,1,&item)){for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);return 0;}if(!list_push(l,&item)){value_free(&item);for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);snprintf(p->error,sizeof(p->error),"out of memory growing list");return 0;}value_free(&item);skip_ws(p);if(*p->cursor==','){p->cursor++;skip_ws(p);if(*p->cursor==']')break;}else if(*p->cursor!=']'){snprintf(p->error,sizeof(p->error),"expected ',' or ']' in list");for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);return 0;}}if(*p->cursor!=']'){snprintf(p->error,sizeof(p->error),"unterminated list");for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);return 0;}p->cursor++;out->type=V_LIST;out->list=l;return 1;}
    if(*p->cursor=='{'){
        p->cursor++;skip_ws(p);if(*p->cursor=='}'){p->cursor++;out->type=V_DICT;out->dict=dict_new();return out->dict!=NULL;}
        Value first=v_none();if(!parse_expr(p,1,&first))return 0;skip_ws(p);
        if(*p->cursor==':'){
            DictObj*dict=dict_new();if(!dict){value_free(&first);snprintf(p->error,sizeof(p->error),"out of memory creating dict");return 0;}
            for(;;){p->cursor++;Value val=v_none();if(!parse_expr(p,1,&val)){value_free(&first);value_free(&val);goto dict_fail;}char*k=value_string(&first);if(!k||!dict_set(dict,k,&val)){free(k);value_free(&first);value_free(&val);goto dict_fail;}free(k);value_free(&first);value_free(&val);skip_ws(p);if(*p->cursor==','){p->cursor++;skip_ws(p);if(*p->cursor=='}')break;if(!parse_expr(p,1,&first))goto dict_fail;skip_ws(p);if(*p->cursor!=':'){value_free(&first);snprintf(p->error,sizeof(p->error),"expected ':' in dict");goto dict_fail;}continue;}if(*p->cursor=='}')break;snprintf(p->error,sizeof(p->error),"expected ',' or '}' in dict");goto dict_fail;}if(*p->cursor!='}'){snprintf(p->error,sizeof(p->error),"unterminated dict");goto dict_fail;}p->cursor++;out->type=V_DICT;out->dict=dict;return 1;
          dict_fail: for(size_t i=0;i<dict->count;i++){free(dict->items[i].key);value_free(&dict->items[i].value);}free(dict->items);free(dict);return 0;
        } else {
            ListObj*set=list_new();if(!set){value_free(&first);return 0;}if(!list_push(set,&first)){value_free(&first);free(set);return 0;}value_free(&first);while(1){skip_ws(p);if(*p->cursor==','){p->cursor++;skip_ws(p);if(*p->cursor=='}')break;Value item=v_none();if(!parse_expr(p,1,&item)){for(size_t i=0;i<set->count;i++)value_free(&set->items[i]);free(set->items);free(set);return 0;}if(!list_contains(set,&item)&&!list_push(set,&item)){value_free(&item);for(size_t i=0;i<set->count;i++)value_free(&set->items[i]);free(set->items);free(set);return 0;}value_free(&item);}else if(*p->cursor=='}')break;else{snprintf(p->error,sizeof(p->error),"expected ',' or '}' in set");for(size_t i=0;i<set->count;i++)value_free(&set->items[i]);free(set->items);free(set);return 0;}}if(*p->cursor!='}'){snprintf(p->error,sizeof(p->error),"unterminated set");return 0;}p->cursor++;out->type=V_SET;out->list=set;return 1;
        }
    }
    if(*p->cursor=='$' || ident_start(*p->cursor)){
        if(!parse_identifier_text(p,&id)){snprintf(p->error,sizeof(p->error),"invalid identifier");return 0;}*out=lookup_identifier(p,id);free(id);return p->error[0]=='\0';
    }
    snprintf(p->error,sizeof(p->error),"unexpected character '%c' in expression",*p->cursor);return 0;
}

static int string_in_string(const char *needle,const char *hay) { return strstr(hay?hay:"",needle?needle:"")!=NULL; }
static int contains_value(const Value *needle,const Value *hay) {
    if(hay->type==V_STRING){char*n=value_string(needle);int r=n&&string_in_string(n,hay->text);free(n);return r;}
    if(hay->type==V_LIST||hay->type==V_SET)return list_contains(hay->list,needle);
    if(hay->type==V_DICT){char*k=value_string(needle);int yes=dict_find(hay->dict,k)>=0;free(k);return yes;}
    return 0;
}
static int binary_apply(Parser *p,const char *op,Value *a,Value *b,Value *out) {
    *out=v_none();
    if(strcmp(op,"+")==0){
        if(a->type==V_CALLABLE&&b->type==V_CALLABLE){
#ifdef _WIN32
            const char *sep=" & ";
#else
            const char *sep="; ";
#endif
            size_t na=strlen(a->text),nb=strlen(b->text),ns=strlen(sep);if(na>SIZE_MAX-nb-ns-1){snprintf(p->error,sizeof(p->error),"callable composition too large");return 0;}char*q=(char*)malloc(na+nb+ns+1);if(!q)return 0;memcpy(q,a->text,na);memcpy(q+na,sep,ns);memcpy(q+na+ns,b->text,nb);q[na+ns+nb]=0;*out=v_text(V_CALLABLE,q);free(q);return out->type!=V_NONE;
        }
        if((a->type==V_LIST||a->type==V_SET)&&(b->type==V_LIST||b->type==V_SET)){ListObj*l=list_new();if(!l)return 0;for(size_t i=0;a->list&&i<a->list->count;i++)if(!list_push(l,&a->list->items[i]))goto list_fail;for(size_t i=0;b->list&&i<b->list->count;i++){if(a->type==V_SET||b->type==V_SET){if(list_contains(l,&b->list->items[i]))continue;}if(!list_push(l,&b->list->items[i]))goto list_fail;}out->type=(a->type==V_SET&&b->type==V_SET)?V_SET:V_LIST;out->list=l;return 1;list_fail:for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);snprintf(p->error,sizeof(p->error),"out of memory combining collections");return 0;}
        if(a->type==V_STRING||b->type==V_STRING){char*as=value_string(a),*bs=value_string(b);if(!as||!bs){free(as);free(bs);return 0;}size_t na=strlen(as),nb=strlen(bs);char*q=(char*)malloc(na+nb+1);if(!q){free(as);free(bs);return 0;}memcpy(q,as,na);memcpy(q+na,bs,nb+1);*out=v_text(V_STRING,q);free(as);free(bs);free(q);return out->type!=V_NONE;}
        if(a->type==V_NUMBER||a->type==V_BOOL){if(b->type!=V_NUMBER&&b->type!=V_BOOL){snprintf(p->error,sizeof(p->error),"'+' requires compatible values");return 0;}*out=v_num(a->number+b->number,a->integral&&b->integral);return 1;}
    }
    if(strcmp(op,"-")==0&&a->type==V_SET&&b->type==V_SET){ListObj*l=list_new();if(!l)return 0;for(size_t i=0;a->list&&i<a->list->count;i++)if(!list_contains(b->list,&a->list->items[i])&&!list_push(l,&a->list->items[i])){for(size_t j=0;j<l->count;j++)value_free(&l->items[j]);free(l->items);free(l);return 0;}out->type=V_SET;out->list=l;return 1;}
    if(strcmp(op,"-")==0||strcmp(op,"*")==0||strcmp(op,"/")==0||strcmp(op,"%")==0||strcmp(op,"**")==0){if((a->type!=V_NUMBER&&a->type!=V_BOOL)||(b->type!=V_NUMBER&&b->type!=V_BOOL)){snprintf(p->error,sizeof(p->error),"arithmetic operators require numbers");return 0;}if((strcmp(op,"/")==0||strcmp(op,"%")==0)&&b->number==0){snprintf(p->error,sizeof(p->error),"division by zero");return 0;}double r=0;int integral=a->integral&&b->integral;if(strcmp(op,"-")==0)r=a->number-b->number;else if(strcmp(op,"*")==0)r=a->number*b->number;else if(strcmp(op,"/")==0){if(integral)r=trunc(a->number/b->number);else r=a->number/b->number;}else if(strcmp(op,"%")==0)r=fmod(a->number,b->number);else{r=pow(a->number,b->number);integral=integral&&r==trunc(r);}*out=v_num(r,integral);return 1;}
    if(strcmp(op,"==")==0||strcmp(op,"=")==0||strcmp(op,"!=")==0||strcmp(op,">")==0||strcmp(op,"<")==0||strcmp(op,">=")==0||strcmp(op,"<=")==0||strcmp(op,"m")==0||strcmp(op,"l")==0){int yes=0;if((a->type==V_NUMBER||a->type==V_BOOL)&&(b->type==V_NUMBER||b->type==V_BOOL)){if(strcmp(op,"==")==0||strcmp(op,"=")==0)yes=a->number==b->number;else if(strcmp(op,"!=")==0)yes=a->number!=b->number;else if(strcmp(op,">")==0)yes=a->number>b->number;else if(strcmp(op,"<")==0)yes=a->number<b->number;else if(strcmp(op,">=")==0||strcmp(op,"m")==0)yes=a->number>=b->number;else yes=a->number<=b->number;}else if(strcmp(op,"==")==0||strcmp(op,"=")==0||strcmp(op,"!=")==0){yes=value_equal(a,b);if(strcmp(op,"!=")==0)yes=!yes;}else{char*as=value_string(a),*bs=value_string(b);int c=strcmp(as?as:"",bs?bs:"");free(as);free(bs);if(strcmp(op,">")==0)yes=c>0;else if(strcmp(op,"<")==0)yes=c<0;else if(strcmp(op,">=")==0||strcmp(op,"m")==0)yes=c>=0;else yes=c<=0;}*out=v_bool(yes);return 1;}
    if(strcmp(op,"in")==0){*out=v_bool(contains_value(a,b));return 1;}
    if(strcmp(op,"and")==0){*out=v_bool(is_truthy(a)&&is_truthy(b));return 1;}
    if(strcmp(op,"or")==0){*out=v_bool(is_truthy(a)||is_truthy(b));return 1;}
    snprintf(p->error,sizeof(p->error),"unsupported operator '%s'",op);return 0;
}
static int operator_peek(Parser *p,char op[8],int *prec,size_t *len) {
    const char *s=p->cursor;skip_ws(p);s=p->cursor;op[0]=0;*len=0;*prec=0;
    if(!strncmp(s,"**",2)){strcpy(op,"**");*len=2;*prec=6;return 1;}
    if(!strncmp(s,"==",2)||!strncmp(s,"!=",2)||!strncmp(s,">=",2)||!strncmp(s,"<=",2)){memcpy(op,s,2);op[2]=0;*len=2;*prec=3;return 1;}
    if(!strncmp(s,"+",1)||!strncmp(s,"-",1)){op[0]=*s;op[1]=0;*len=1;*prec=4;return 1;}
    if(!strncmp(s,"*",1)||!strncmp(s,"/",1)||!strncmp(s,"%",1)){op[0]=*s;op[1]=0;*len=1;*prec=5;return 1;}
    if(*s=='>'||*s=='<'||*s=='='){op[0]=*s;op[1]=0;*len=1;*prec=3;return 1;}
    if(starts_word(s,"in")){strcpy(op,"in");*len=2;*prec=3;return 1;}
    if(starts_word(s,"m")){strcpy(op,"m");*len=1;*prec=3;return 1;}
    if(starts_word(s,"l")){strcpy(op,"l");*len=1;*prec=3;return 1;}
    if(starts_word(s,"and")){strcpy(op,"and");*len=3;*prec=2;return 1;}
    if(starts_word(s,"or")){strcpy(op,"or");*len=2;*prec=1;return 1;}
    return 0;
}
static int parse_expr(Parser *p,int min_prec,Value *out) {
    Value left=v_none();skip_ws(p);
    if(*p->cursor=='-'||*p->cursor=='+'||starts_word(p->cursor,"not")){
        char op=*p->cursor;if(op=='+'||op=='-')p->cursor++;else p->cursor+=3;Value inner=v_none();if(!parse_expr(p,6,&inner))return 0;
        if(op=='-'){if(inner.type!=V_NUMBER&&inner.type!=V_BOOL){value_free(&inner);snprintf(p->error,sizeof(p->error),"unary '-' requires a number");return 0;}left=v_num(-inner.number,inner.integral);}else if(op=='+'){left=inner;}else{left=v_bool(!is_truthy(&inner));value_free(&inner);}
    } else if(!parse_primary(p,&left))return 0;
    for(;;){
        skip_ws(p);
        /* Postfix indexing, attributes, and calls bind more tightly than operators. */
        if(*p->cursor=='['){p->cursor++;Value ix=v_none(),result=v_none();if(!parse_expr(p,1,&ix)){value_free(&left);return 0;}skip_ws(p);if(*p->cursor!=']'){value_free(&left);value_free(&ix);snprintf(p->error,sizeof(p->error),"expected ']' after index");return 0;}p->cursor++;result=value_index(&left,&ix,p);value_free(&left);value_free(&ix);if(p->error[0]){value_free(&result);return 0;}left=result;continue;}
        if(*p->cursor=='.'){p->cursor++;char *prop=NULL;if(!parse_identifier_text(p,&prop)){value_free(&left);snprintf(p->error,sizeof(p->error),"expected property name after '.'");return 0;}Value result=property_value(&left,prop,p);free(prop);value_free(&left);if(p->error[0]){value_free(&result);return 0;}left=result;continue;}
        if(*p->cursor=='('){p->cursor++;Value *args=NULL,result=v_none();size_t argc=0;if(!parse_args(p,&args,&argc)){value_free(&left);return 0;}int ok=call_value(&left,args,argc,&result,p);for(size_t i=0;i<argc;i++)value_free(&args[i]);free(args);value_free(&left);if(!ok||p->error[0]){value_free(&result);return 0;}left=result;continue;}
        char op[8];int prec;size_t olen;if(!operator_peek(p,op,&prec,&olen)||prec<min_prec)break;p->cursor+=olen;Value right=v_none(),res=v_none();int next_min=prec+(strcmp(op,"**")==0?0:1);if(!parse_expr(p,next_min,&right)){value_free(&left);return 0;}if(!binary_apply(p,op,&left,&right,&res)){value_free(&left);value_free(&right);return 0;}value_free(&left);value_free(&right);left=res;
    }
    *out=left;return 1;
}
static int eval_expr(const char *text,Program *program,unsigned long line,Value *out,char *err,size_t errsz) {
    Parser p;memset(&p,0,sizeof(p));p.cursor=text;p.program=program;p.line_number=line;*out=v_none();
    if(!parse_expr(&p,1,out)){value_free(out);snprintf(err,errsz,"%s",p.error[0]?p.error:"invalid expression");return 0;}
    skip_ws(&p);while(*p.cursor=='!'){p.cursor++;skip_ws(&p);}if(*p.cursor){value_free(out);snprintf(err,errsz,"unexpected text after expression: '%s'",p.cursor);return 0;}return 1;
}

static int require_count(const char *name,size_t got,size_t lo,size_t hi,Parser *p) {
    if(got<lo||got>hi){snprintf(p->error,sizeof(p->error),"%s() expects %s%zu argument(s)",name,lo==hi?"exactly ":"at least ",lo);return 0;}return 1;
}
static int eval_builtin(const char *name,Value *args,size_t argc,Value *out,Parser *p) {
    *out=v_none();
    if(strcmp(name,"len")==0){if(!require_count(name,argc,1,1,p))return 0;size_t n=0;switch(args[0].type){case V_STRING:n=strlen(args[0].text?args[0].text:"");break;case V_LIST:case V_SET:n=args[0].list?args[0].list->count:0;break;case V_DICT:n=args[0].dict?args[0].dict->count:0;break;default:snprintf(p->error,sizeof(p->error),"len() expects a string, list, dict, or set");return 0;}*out=v_num((double)n,1);return 1;}
    if(strcmp(name,"push")==0){if(!require_count(name,argc,2,2,p))return 0;if(args[0].type!=V_LIST){snprintf(p->error,sizeof(p->error),"push() expects a List as its first argument");return 0;}if(!list_push(args[0].list,&args[1])){snprintf(p->error,sizeof(p->error),"out of memory in push()");return 0;}*out=value_clone(&args[0]);return 1;}
    if(strcmp(name,"pop")==0){if(!require_count(name,argc,1,1,p))return 0;if(args[0].type!=V_LIST||!args[0].list||!args[0].list->count){snprintf(p->error,sizeof(p->error),"pop() expects a non-empty List");return 0;}ListObj*l=args[0].list;*out=l->items[l->count-1];l->items[l->count-1]=v_none();l->count--;return 1;}
    if(strcmp(name,"keys")==0||strcmp(name,"values")==0){if(!require_count(name,argc,1,1,p))return 0;if(args[0].type!=V_DICT){snprintf(p->error,sizeof(p->error),"%s() expects a Dict",name);return 0;}ListObj*l=list_new();if(!l)return 0;for(size_t i=0;args[0].dict&&i<args[0].dict->count;i++){Value v=strcmp(name,"keys")==0?v_text(V_STRING,args[0].dict->items[i].key):value_clone(&args[0].dict->items[i].value);if(!list_push(l,&v)){value_free(&v);for(size_t j=0;j<l->count;j++)value_free(&l->items[j]);free(l->items);free(l);return 0;}value_free(&v);}out->type=V_LIST;out->list=l;return 1;}
    if(strcmp(name,"math.floor")==0||strcmp(name,"math.ceil")==0||strcmp(name,"math.sqrt")==0||strcmp(name,"math.abs")==0){if(!require_count(name,argc,1,1,p))return 0;if(args[0].type!=V_NUMBER&&args[0].type!=V_BOOL){snprintf(p->error,sizeof(p->error),"%s() expects a number",name);return 0;}double x=args[0].number,r=x;if(strcmp(name,"math.floor")==0)r=floor(x);else if(strcmp(name,"math.ceil")==0)r=ceil(x);else if(strcmp(name,"math.sqrt")==0){if(x<0){snprintf(p->error,sizeof(p->error),"math.sqrt() domain error");return 0;}r=sqrt(x);}else r=fabs(x);*out=v_num(r,r==trunc(r));return 1;}
    if(strcmp(name,"math.pow")==0||strcmp(name,"math.max")==0||strcmp(name,"math.min")==0){if(!require_count(name,argc,2,2,p))return 0;if((args[0].type!=V_NUMBER&&args[0].type!=V_BOOL)||(args[1].type!=V_NUMBER&&args[1].type!=V_BOOL)){snprintf(p->error,sizeof(p->error),"%s() expects numbers",name);return 0;}double x=args[0].number,y=args[1].number,r;if(strcmp(name,"math.pow")==0)r=pow(x,y);else if(strcmp(name,"math.max")==0)r=x>y?x:y;else r=x<y?x:y;*out=v_num(r,args[0].integral&&args[1].integral&&r==trunc(r));return 1;}
    if(strcmp(name,"random.randint")==0){if(!require_count(name,argc,2,2,p))return 0;if(args[0].type!=V_NUMBER||args[1].type!=V_NUMBER||args[0].number>args[1].number){snprintf(p->error,sizeof(p->error),"random.randint() expects ordered integer bounds");return 0;}long lo=(long)args[0].number,hi=(long)args[1].number;if(!g_random_state){g_random_state=(unsigned int)time(NULL)^0xa5c31e27u;}g_random_state=g_random_state*1664525u+1013904223u;unsigned long span=(unsigned long)(hi-lo)+1ul;*out=v_num((double)(lo+(long)((unsigned long)g_random_state%span)),1);return 1;}
    if(strcmp(name,"random.random")==0){if(!require_count(name,argc,0,0,p))return 0;if(!g_random_state)g_random_state=(unsigned int)time(NULL)^0xa5c31e27u;g_random_state=g_random_state*1664525u+1013904223u;*out=v_num((double)g_random_state/4294967296.0,0);return 1;}
    if(strcmp(name,"os.system")==0||strcmp(name,"os")==0){if(!require_count(name,argc,1,1,p))return 0;char*cmd=value_string(&args[0]);if(!cmd){snprintf(p->error,sizeof(p->error),"out of memory converting shell command");return 0;}int rc=system(cmd);free(cmd);if(rc==-1){snprintf(p->error,sizeof(p->error),"could not start shell command: %s",strerror(errno));return 0;}*out=v_num((double)rc,1);return 1;}
    if(strcmp(name,"str")==0){if(!require_count(name,argc,1,1,p))return 0;char*s=value_string(&args[0]);if(!s)return 0;*out=v_text(V_STRING,s);free(s);return out->type!=V_NONE;}
    if(strcmp(name,"int")==0||strcmp(name,"float")==0){if(!require_count(name,argc,1,1,p))return 0;if(args[0].type==V_NUMBER||args[0].type==V_BOOL){double x=args[0].number;*out=v_num(strcmp(name,"int")==0?trunc(x):x,strcmp(name,"int")==0);return 1;}char*s=value_string(&args[0]),*e=NULL;if(!s)return 0;errno=0;double x=strtod(s,&e);while(e&&isspace((unsigned char)*e))e++;if(errno||e==s||!e||*e){free(s);snprintf(p->error,sizeof(p->error),"cannot convert value to %s",name);return 0;}free(s);*out=v_num(strcmp(name,"int")==0?trunc(x):x,strcmp(name,"int")==0);return 1;}
    if(strcmp(name,"type")==0){if(!require_count(name,argc,1,1,p))return 0;const char*t="None";switch(args[0].type){case V_BOOL:t="bool";break;case V_NUMBER:t=args[0].integral?"int":"float";break;case V_STRING:t="str";break;case V_LIST:t="list";break;case V_DICT:t="dict";break;case V_SET:t="set";break;case V_CALLABLE:t="callable";break;case V_FUNCTION:t="function";break;case V_MODULE:t="module";break;default:break;}*out=v_text(V_STRING,t);return 1;}
    if(strcmp(name,"range")==0){if(argc<1||argc>3){snprintf(p->error,sizeof(p->error),"range() expects 1 to 3 arguments");return 0;}long start=0,stop=0,step=1;if(argc==1)stop=(long)args[0].number;else{start=(long)args[0].number;stop=(long)args[1].number;if(argc==3)step=(long)args[2].number;}if(step==0){snprintf(p->error,sizeof(p->error),"range() step cannot be zero");return 0;}ListObj*l=list_new();if(!l)return 0;for(long x=start;(step>0?x<stop:x>stop);x+=step){Value v=v_num((double)x,1);if(!list_push(l,&v)){value_free(&v);for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);return 0;}if(l->count>1000000){snprintf(p->error,sizeof(p->error),"range() too large");for(size_t i=0;i<l->count;i++)value_free(&l->items[i]);free(l->items);free(l);return 0;}}out->type=V_LIST;out->list=l;return 1;}
    if(strcmp(name,"exit")==0){g_should_quit=1;*out=v_none();return 1;}
    snprintf(p->error,sizeof(p->error),"unknown built-in '%s'",name);return 0;
}

static int push_line(Program *p,const char *line,unsigned long lineno) {
    if(p->line_count==p->line_capacity){size_t nc=p->line_capacity?p->line_capacity*2:64;char**ls=(char**)realloc(p->lines,nc*sizeof(char*));if(!ls)return 0;p->lines=ls;unsigned long*ln=(unsigned long*)realloc(p->line_numbers,nc*sizeof(unsigned long));if(!ln)return 0;p->line_numbers=ln;p->line_capacity=nc;}
    char *normalized = dup_s(line);
    if (!normalized) return 0;
    size_t end = strlen(normalized);
    while (end > 0 && isspace((unsigned char)normalized[end - 1])) end--;
    /* Accept a trailing backslash as a line-ending marker in compact examples. */
    if (end > 0 && normalized[end - 1] == '\\') normalized[end - 1] = '\0';
    p->lines[p->line_count]=normalized;
    p->line_numbers[p->line_count]=lineno;
    p->line_count++;
    return 1;
}
static int count_triple_delims(const char *s) { int n=0;char q=0;for(size_t i=0;s[i];i++){if((s[i]=='\''||s[i]=='"')&&s[i+1]==s[i]&&s[i+2]==s[i]){q=s[i];n++;i+=2;while(s[i+1]&&!(s[i+1]==q&&s[i+2]==q&&s[i+3]==q))i++;if(s[i+1])i+=3;}}return n%2; }
static Program *find_loaded_program(const char *path) {
    for(size_t i=0;i<g_program_count;i++)if(strcmp(g_programs[i]->path,path)==0)return g_programs[i];return NULL;
}
static char *absoluteish_path(const char *base,const char *name) {
    size_t nb=strlen(base),nn=strlen(name);char *p=(char*)malloc(nb+nn+2);if(!p)return NULL;memcpy(p,base,nb);if(nb&&base[nb-1]!='/'&&base[nb-1]!='\\')p[nb++]='/';memcpy(p+nb,name,nn+1);return p;
}
static char *directory_of(const char *path) { const char *slash1=strrchr(path,'/'),*slash2=strrchr(path,'\\'),*s=slash1;if(!s||(slash2&&slash2>s))s=slash2;if(!s)return dup_s(".");return dup_n(path,(size_t)(s-path)); }
static Program *load_program(const char *path) {
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    Program *p=(Program*)calloc(1,sizeof(*p));if(!p){fclose(f);return NULL;}p->path=dup_s(path);if(!p->path){fclose(f);free(p);return NULL;}
    char *line=NULL;size_t cap=0,n=0;unsigned long lineNo=0;int c;int triple=0;unsigned long logicalStart=1;
    while((c=fgetc(f))!=EOF){if(c=='\r')continue;if(c=='\n'){
        lineNo++;
        if(!triple){if(!line)line=dup_s("");if(!line||!push_line(p,line,logicalStart)){free(line);fclose(f);return NULL;}free(line);line=NULL;n=cap=0;logicalStart=lineNo+1;}
        else {if(!append_char(&line,&n,&cap,'\n')){free(line);fclose(f);return NULL;}}
        continue;
      }
      if(!append_char(&line,&n,&cap,(char)c)){free(line);fclose(f);return NULL;}
      /* Toggle multiline triple strings only when the delimiter is not escaped. */
      if(n>=3&&(line[n-1]=='\''||line[n-1]=='"')&&line[n-2]==line[n-1]&&line[n-3]==line[n-1]){
        size_t back=0;for(size_t j=n-3;j>0&&line[j-1]=='\\';j--)back++;if(back%2==0)triple=!triple;
      }
    }
    if(line||n){lineNo++;if(!line)line=dup_s("");if(!line||!push_line(p,line,logicalStart)){free(line);fclose(f);return NULL;}}free(line);fclose(f);
    if(g_program_count>=VULPIN_MAX_PROGRAMS){free(p->path);free(p);return NULL;}g_programs[g_program_count++]=p;return p;
}
static void strip_comment(char *line);

static char *function_header(const char *line,char **name_out,char ***args_out,size_t *argc_out) {
    char *copy=dup_s(line);if(!copy)return NULL;char*s=trim_left(copy);if(*s!='F'){free(copy);return NULL;}s++;while(isspace((unsigned char)*s))s++;if(!ident_start(*s)){free(copy);return NULL;}char *ns=s++;while(ident_char(*s))s++;char *name=dup_n(ns,(size_t)(s-ns));while(isspace((unsigned char)*s))s++;if(*s!='('){free(name);free(copy);return NULL;}s++;char **args=NULL;size_t count=0,cap=0;while(1){while(isspace((unsigned char)*s))s++;if(*s==')'){s++;break;}if(!ident_start(*s)){free(name);free(copy);for(size_t i=0;i<count;i++)free(args[i]);free(args);return NULL;}char*a=s++;while(ident_char(*s))s++;if(count==cap){size_t nc=cap?cap*2:4;char**q=(char**)realloc(args,nc*sizeof(char*));if(!q){free(name);free(copy);return NULL;}args=q;cap=nc;}args[count++]=dup_n(a,(size_t)(s-a));while(isspace((unsigned char)*s))s++;if(*s==','){s++;continue;}if(*s==')'){s++;break;}free(name);free(copy);for(size_t i=0;i<count;i++)free(args[i]);free(args);return NULL;}while(isspace((unsigned char)*s))s++;if(*s&&*s!='#'){free(name);free(copy);for(size_t i=0;i<count;i++)free(args[i]);free(args);return NULL;}*name_out=name;*args_out=args;*argc_out=count;return copy;
}
static int prepare_program(Program *p) {
    if(p->prepared)return 1;p->function_skip=(unsigned char*)calloc(p->line_count?p->line_count:1,1);p->function_end=(size_t*)calloc(p->line_count?p->line_count:1,sizeof(size_t));if(!p->function_skip||!p->function_end)return 0;
    for(size_t i=0;i<p->line_count;i++){
        char *name=NULL,**args=NULL;size_t argc=0;char *copy=function_header(p->lines[i],&name,&args,&argc);if(!copy)continue;free(copy);size_t end=i+1;for(;end<p->line_count;end++){char*t=dup_s(p->lines[end]);if(!t)break;strip_comment(t);char*z=trim_left(t);trim_right(z);int close=strcmp(z,"~")==0;free(t);if(close)break;}if(end>=p->line_count){diagnostic_at(p,p->line_numbers[i],VULPIN_STYLE_ERROR,"function '%s' is missing its '~' terminator",name);free(name);for(size_t j=0;j<argc;j++)free(args[j]);free(args);continue;}
        if(p->def_count==p->def_capacity){size_t nc=p->def_capacity?p->def_capacity*2:8;FunctionDef*q=(FunctionDef*)realloc(p->defs,nc*sizeof(FunctionDef));if(!q){free(name);for(size_t j=0;j<argc;j++)free(args[j]);free(args);return 0;}p->defs=q;p->def_capacity=nc;}
        FunctionDef*d=&p->defs[p->def_count++];memset(d,0,sizeof(*d));d->name=name;d->args=args;d->arg_count=argc;d->program=p;d->body_start=i+1;d->body_end=end;
        p->function_skip[i]=1;p->function_end[i]=end;i=end;
    }p->prepared=1;return 1;
}
static int bind_program(Program *p,const char *prefix,int plugin_aliases) {
    if(!prepare_program(p))return 0;
    for(size_t i=0;i<p->def_count;i++){
        Function *fn=(Function*)calloc(1,sizeof(Function));if(!fn)return 0;fn->def=p->defs[i];char full[512];if(prefix&&*prefix)snprintf(full,sizeof(full),"%s.%s",prefix,p->defs[i].name);else snprintf(full,sizeof(full),"%s",p->defs[i].name);if(!bind_function(full,fn)){free(fn);return 0;}if(plugin_aliases&&!bind_function(p->defs[i].name,fn)){free(fn);return 0;}
    }return 1;
}

static void strip_comment(char *line) {
    char quote=0;int triple=0,escaped=0;
    for(size_t i=0;line[i];i++){
        if(quote){
            if(escaped){escaped=0;continue;}
            if(line[i]=='\\'){escaped=1;continue;}
            if(triple){if(line[i]==quote&&line[i+1]==quote&&line[i+2]==quote){i+=2;quote=0;triple=0;}}
            else if(line[i]==quote)quote=0;
            continue;
        }
        if((line[i]=='\''||line[i]=='"')&&line[i+1]==line[i]&&line[i+2]==line[i]){quote=line[i];triple=1;i+=2;continue;}
        if(line[i]=='\''||line[i]=='"'){quote=line[i];continue;}
        if(line[i]=='#'){line[i]='\0';return;}
    }
}
static int top_level_char(const char *s,char target) {
    char q=0;int triple=0,esc=0;int par=0,br=0,curly=0;
    for(size_t i=0;s[i];i++){
      char c=s[i];if(q){if(esc){esc=0;continue;}if(c=='\\'){esc=1;continue;}if(triple&&c==q&&s[i+1]==q&&s[i+2]==q){i+=2;q=0;triple=0;}else if(!triple&&c==q)q=0;continue;}
      if((c=='\''||c=='"')&&s[i+1]==c&&s[i+2]==c){q=c;triple=1;i+=2;continue;}if(c=='\''||c=='"'){q=c;continue;}
      if(c=='(')par++;else if(c==')'&&par>0)par--;else if(c=='[')br++;else if(c==']'&&br>0)br--;else if(c=='{')curly++;else if(c=='}'&&curly>0)curly--;
      else if(c==target&&par==0&&br==0&&curly==0)return (int)i;
    }return -1;
}
static int find_assignment(char *line,char **lhs,char **rhs) {
    char q=0;int triple=0,esc=0,par=0,br=0,curly=0;
    for(char*p=line;*p;p++){
        if(q){if(esc){esc=0;continue;}if(*p=='\\'){esc=1;continue;}if(triple){if(*p==q&&p[1]==q&&p[2]==q){p+=2;q=0;triple=0;}}else if(*p==q)q=0;continue;}
        if((*p=='\''||*p=='"')&&p[1]==*p&&p[2]==*p){q=*p;triple=1;p+=2;continue;}if(*p=='\''||*p=='"'){q=*p;continue;}
        if(*p=='(')par++;else if(*p==')'&&par>0)par--;else if(*p=='[')br++;else if(*p==']'&&br>0)br--;else if(*p=='{')curly++;else if(*p=='}'&&curly>0)curly--;
        else if(*p=='='&&par==0&&br==0&&curly==0){if(p[1]=='='||(p>line&&(p[-1]=='='||p[-1]=='!'||p[-1]=='<'||p[-1]=='>')))continue;char*e=p;while(e>line&&isspace((unsigned char)e[-1]))e--;char*s=line;while(s<e&&isspace((unsigned char)*s))s++;if(s==e)return 0;*e='\0';*lhs=s;*rhs=p+1;return 1;}
    }return 0;
}
static int find_assignment_operator(char *line,char **lhs,char **rhs) {
    /* Shared assignment parser also supports container[index] = value. */
    if(!find_assignment(line,lhs,rhs))return 0;char*s=trim_left(*lhs);trim_right(s);if(!*s)return 0;
    if(!ident_start(*s))return 0;size_t i=1;while(ident_char(s[i]))i++;if(s[i]=='\0')return 1;
    if(s[i]=='['){char *close=strrchr(s,']');if(close&&close[1]=='\0')return 1;}return 0;
}
static int eval_prefix(const char *text,Program *p,unsigned long line,Value*out,const char **rest,char *err,size_t esz){Parser ps;memset(&ps,0,sizeof(ps));ps.cursor=text;ps.program=p;ps.line_number=line;*out=v_none();if(!parse_expr(&ps,1,out)){value_free(out);snprintf(err,esz,"%s",ps.error[0]?ps.error:"invalid expression");return 0;}skip_ws(&ps);if(rest)*rest=ps.cursor;return 1;}
static int invoke_comma_callables(const char *text,Program*p,unsigned long line,char*err,size_t esz) {
    size_t cap=0,count=0;Value *vals=NULL;const char*st=text;char q=0;int triple=0,esc=0,par=0,br=0,curly=0;int valid=1;
    for(const char*c=text;;c++){
      char ch=*c;int sep=0;if(!ch)sep=1;else if(q){if(esc)esc=0;else if(ch=='\\')esc=1;else if(triple&&ch==q&&c[1]==q&&c[2]==q){c+=2;q=0;triple=0;}else if(!triple&&ch==q)q=0;}
      else if((ch=='\''||ch=='"')&&c[1]==ch&&c[2]==ch){q=ch;triple=1;c+=2;}else if(ch=='\''||ch=='"')q=ch;else if(ch=='(')par++;else if(ch==')'&&par>0)par--;else if(ch=='[')br++;else if(ch==']'&&br>0)br--;else if(ch=='{')curly++;else if(ch=='}'&&curly>0)curly--;else if(ch==','&&par==0&&br==0&&curly==0)sep=1;
      if(sep){char*seg=dup_n(st,(size_t)(c-st));if(!seg){snprintf(err,esz,"out of memory parsing callable list");valid=0;break;}char*t=trim_left(seg);trim_right(t);Value v=v_none();if(!*t||!eval_expr(t,p,line,&v,err,esz)){free(seg);value_free(&v);valid=0;break;}free(seg);if(v.type!=V_CALLABLE){value_free(&v);snprintf(err,esz,"comma-separated G/P arguments must be callable objects");valid=0;break;}if(count==cap){size_t nc=cap?cap*2:4;Value*x=(Value*)realloc(vals,nc*sizeof(Value));if(!x){value_free(&v);snprintf(err,esz,"out of memory parsing callable list");valid=0;break;}vals=x;cap=nc;}vals[count++]=v;if(!ch)break;st=c+1;}
    }
    if(valid)for(size_t i=0;i<count;i++){if(system(vals[i].text?vals[i].text:"")==-1){snprintf(err,esz,"could not start command: %s",strerror(errno));valid=0;break;}}
    for(size_t i=0;i<count;i++)value_free(&vals[i]);free(vals);return valid;
}
static char *base_name_no_ext(const char *path) {
    const char *s=strrchr(path,'/');const char *b=strrchr(path,'\\');if(!s||(b&&b>s))s=b;s=s?s+1:path;char *n=dup_s(s);if(!n)return NULL;char *dot=strrchr(n,'.');if(dot)*dot='\0';return n;
}
static Program *load_program_candidate(const char *base,const char *filename) {
    char *p=absoluteish_path(base,filename);if(!p)return NULL;Program *loaded=find_loaded_program(p);if(loaded){free(p);return loaded;}Program *result=load_program(p);if(!result){free(p);return NULL;}free(p);return result;
}
static Program *find_module_program(const char *name, Program *from) {
    char candidate[512];
    Program *loaded = NULL;
    char *directory = from ? directory_of(from->path) : NULL;
    if (directory) {
        snprintf(candidate, sizeof(candidate), "%s.vul", name);
        loaded = load_program_candidate(directory, candidate);
        if (!loaded) {
            snprintf(candidate, sizeof(candidate), "%s.v", name);
            loaded = load_program_candidate(directory, candidate);
        }
        if (loaded) { free(directory); return loaded; }
    }
    free(directory);
    snprintf(candidate, sizeof(candidate), "%s.vul", name);
    loaded = load_program_candidate(".", candidate);
    if (!loaded) {
        snprintf(candidate, sizeof(candidate), "%s.v", name);
        loaded = load_program_candidate(".", candidate);
    }
    if (loaded) return loaded;
    snprintf(candidate, sizeof(candidate), "vinit/%s.vul", name);
    directory = from ? directory_of(from->path) : dup_s(".");
    if (!directory) return NULL;
    loaded = load_program_candidate(directory, candidate);
    free(directory);
    return loaded;
}
static int do_import(const char *module,Program *p,unsigned long line) {
    Value mv=v_text(V_MODULE,module);if(mv.type==V_NONE)return 0;if(!env_set(module,&mv)){value_free(&mv);return 0;}value_free(&mv);
    if(strcmp(module,"math")==0||strcmp(module,"random")==0||strcmp(module,"os")==0||strcmp(module,"sys")==0)return 1;
    Program *mp=find_module_program(module,p);if(!mp){diagnostic_at(p,line,VULPIN_STYLE_ERROR,"cannot import module '%s' (expected %s.vul)",module,module);return 0;}
    mp->module_name=dup_s(module);if(!bind_program(mp,module,0)){diagnostic_at(p,line,VULPIN_STYLE_ERROR,"could not register module '%s'",module);return 0;}return 1;
}
static int load_plugins(Program *main_program) {
    char *base = directory_of(main_program && main_program->path ? main_program->path : ".");
    if (!base) return 0;
#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s\\vinit\\*.vul", base);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1) { free(base); return 1; }
    do {
        char rel[512];
        snprintf(rel, sizeof(rel), "vinit/%s", fd.name);
        Program *plugin = load_program_candidate(base, rel);
        if (plugin) {
            char *name = base_name_no_ext(fd.name);
            if (name) {
                if (bind_program(plugin, name, 1)) {
                    Value mv = v_text(V_MODULE, name);
                    (void)env_set(name, &mv);
                    value_free(&mv);
                }
                free(name);
            }
        }
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    char folder[1024];
    snprintf(folder, sizeof(folder), "%s/vinit", base);
    DIR *d = opendir(folder);
    if (!d) { free(base); return 1; }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        size_t n = strlen(ent->d_name);
        if (n < 5 || strcmp(ent->d_name + n - 4, ".vul") != 0) continue;
        char rel[512];
        snprintf(rel, sizeof(rel), "vinit/%s", ent->d_name);
        Program *plugin = load_program_candidate(base, rel);
        if (plugin) {
            char *name = base_name_no_ext(ent->d_name);
            if (name) {
                if (bind_program(plugin, name, 1)) {
                    Value mv = v_text(V_MODULE, name);
                    (void)env_set(name, &mv);
                    value_free(&mv);
                }
                free(name);
            }
        }
    }
    closedir(d);
#endif
    free(base);
    return 1;
}
static Flow exec_statement(Program *p,size_t index,size_t limit);

static int find_loop_end(Program *p,size_t start,size_t limit) {
    int depth=1;
    for(size_t i=start+1;i<limit;i++){
        char *q=dup_s(p->lines[i]); if(!q) continue;
        strip_comment(q); char *s=trim_left(q); trim_right(s);
        if((*s=='@'||(*s=='O'&&(isspace((unsigned char)s[1])||ident_start(s[1])))) && s[1]) depth++;
        else if(strcmp(s,"&")==0){
            if(--depth==0){free(q);return (int)i;}
        }
        free(q);
    }
    return (int)limit;
}
static int line_is_conditional_jump(const char *s) {
    char q=0;int esc=0,dep=0;for(size_t i=0;s[i];i++){if(q){if(esc)esc=0;else if(s[i]=='\\')esc=1;else if(s[i]==q)q=0;continue;}if(s[i]=='\''||s[i]=='"'){q=s[i];continue;}if(s[i]=='('||s[i]=='['||s[i]=='{')dep++;else if((s[i]==')'||s[i]==']'||s[i]=='}')&&dep)dep--;else if(!dep&&s[i]=='J'&&(i==0||isspace((unsigned char)s[i-1]))&&isspace((unsigned char)s[i+1]))return 1;}return 0;
}
static int find_jump_suffix(char *s,char **condition,char **label) {
    char q=0;int esc=0,depth=0;for(char*p=s;*p;p++){if(q){if(esc)esc=0;else if(*p=='\\')esc=1;else if(*p==q)q=0;continue;}if(*p=='\''||*p=='"'){q=*p;continue;}if(*p=='('||*p=='['||*p=='{')depth++;else if((*p==')'||*p==']'||*p=='}')&&depth)depth--;else if(!depth&&*p=='J'&&(p==s||isspace((unsigned char)p[-1]))&&isspace((unsigned char)p[1])){*p='\0';*condition=trim_left(s);char*l=trim_left(p+1);trim_right(l);*label=dup_s(l);return *label!=NULL;}}return 0;
}
static int find_label(Program *p,const char *name,size_t start,size_t end) {
    for(size_t i=start;i<end;i++){
        char *q=dup_s(p->lines[i]); if(!q) continue;
        strip_comment(q); char *s=trim_left(q); trim_right(s);
        if(*s=='L'&&isspace((unsigned char)s[1])){
            char*l=trim_left(s+1);trim_right(l);
            if(strcmp(l,name)==0){free(q);return(int)i;}
        }
        free(q);
    }
    return -1;
}
static Flow exec_range(Program *p,size_t start,size_t end) {
    Flow f=flow_make(FLOW_NORMAL);if(!p)return f;if(end>p->line_count)end=p->line_count;
    for(size_t i=start;i<end&&!g_should_quit;){
        if(p->function_skip&&p->function_skip[i]){size_t e=p->function_end[i];i=(e>=i&&e<end)?e+1:i+1;continue;}
        f=exec_statement(p,i,end);
        if(f.code==FLOW_NORMAL){size_t next=f.has_next?f.next_index:i+1;flow_free(&f);i=(next>i&&next<=end)?next:i+1;continue;}
        if(f.code==FLOW_JUMP){int target=f.label?find_label(p,f.label,0,p->line_count):-1;if(target>=0&&(size_t)target>=start&&(size_t)target<end){flow_free(&f);i=(size_t)target;continue;}return f;}
        return f;
    }
    if(g_should_quit)f.code=FLOW_QUIT;return f;
}
static Value eval_function(Function *fn,Value *args,size_t argc,Parser *caller) {
    Value ret=v_none();if(!fn){snprintf(caller->error,sizeof(caller->error),"unknown function");return ret;}
    if((int)argc!=(int)fn->def.arg_count){snprintf(caller->error,sizeof(caller->error),"function '%s' expects %zu argument(s), got %zu",fn->def.name,fn->def.arg_count,argc);return ret;}
    if(g_call_depth>=VULPIN_MAX_CALL_DEPTH){snprintf(caller->error,sizeof(caller->error),"maximum function call depth exceeded");return ret;}
    Env local={NULL,0,0,g_env};Env *old=g_env;g_env=&local;g_call_depth++;
    int ok=1;for(size_t i=0;i<argc;i++)if(!env_set(fn->def.args[i],&args[i])){ok=0;break;}
    Flow f=flow_make(FLOW_NORMAL);if(ok)f=exec_range(fn->def.program,fn->def.body_start,fn->def.body_end);
    if(!ok){snprintf(caller->error,sizeof(caller->error),"out of memory creating function scope");}
    else if(f.code==FLOW_RETURN){ret=f.value;f.value=v_none();}
    else if(f.code==FLOW_ERROR){snprintf(caller->error,sizeof(caller->error),"%s",g_runtime_error[0]?g_runtime_error:"function failed");}
    else if(f.code==FLOW_JUMP){snprintf(caller->error,sizeof(caller->error),"jump target '%s' is outside the function",f.label?f.label:"");}
    flow_free(&f);g_call_depth--;g_env=old;env_destroy(&local);return ret;
}
static Flow exec_statement_text(Program *p,size_t index,char *text);
static int find_if_separator(Program *p,size_t start,size_t end) {
    int nested=0;
    for(size_t i=start;i<end;i++){
        char *copy=dup_s(p->lines[i]); if(!copy) continue;
        strip_comment(copy); char *s=trim_left(copy); trim_right(s);
        if(*s=='?' && s[1]!=':' && !line_is_conditional_jump(s)) nested++;
        else if(strcmp(s,";")==0){
            if(nested>0) nested--; else { free(copy); return (int)i; }
        } else if(*s==':' && nested==0){ free(copy); return (int)i; }
        free(copy);
    }
    return (int)end;
}
static int parse_branch_header(Program *p,size_t header_index,int *condition_ok,char **inline_cmd) {
    char *copy=dup_s(p->lines[header_index]); if(!copy) return 0;
    char *h=trim_left(copy); trim_right(h); if(*h==':') h++;
    h=trim_left(h); *inline_cmd=NULL;
    if(*h=='?'){
        h++; const char *rest=NULL; char err[512]={0}; Value test=v_none();
        if(!eval_prefix(h,p,p->line_numbers[header_index],&test,&rest,err,sizeof(err))){
            diagnostic_at(p,p->line_numbers[header_index],VULPIN_STYLE_ERROR,"%s",err);free(copy);return 0;
        }
        *condition_ok=is_truthy(&test);value_free(&test);rest=trim_left((char *)rest);
        if(*rest) *inline_cmd=dup_s(rest);
    } else {
        *condition_ok=1;
        if(*h) *inline_cmd=dup_s(h);
    }
    free(copy); return 1;
}
static Flow exec_if(Program *p,size_t index,size_t limit) {
    Flow f=flow_make(FLOW_NORMAL); char *line=dup_s(p->lines[index]);
    if(!line) return runtime_error(p,p->line_numbers[index],"out of memory parsing if statement");
    strip_comment(line);trim_right(line);char *s=trim_left(line),*cond_jump=NULL,*jump_label=NULL;
    if(find_jump_suffix(s,&cond_jump,&jump_label)){
        char err[512]={0};Value test=v_none();
        char *jump_condition = trim_left(cond_jump);
        if (*jump_condition == '?') jump_condition++;
        if(!eval_expr(jump_condition,p,p->line_numbers[index],&test,err,sizeof(err))){free(line);free(jump_label);return runtime_error(p,p->line_numbers[index],err);}
        int yes=is_truthy(&test);value_free(&test);free(line);
        if(yes){Flow j=flow_jump(jump_label);free(jump_label);return j;}free(jump_label);return f;
    }
    int end=-1,depth=1;
    for(size_t i=index+1;i<limit;i++){
        char *q=dup_s(p->lines[i]);if(!q)continue;strip_comment(q);char*t=trim_left(q);trim_right(t);
        if(*t=='?'&&t[1]!=':'&&!line_is_conditional_jump(t))depth++;
        else if(strcmp(t,";")==0 && --depth==0){end=(int)i;free(q);break;}
        free(q);
    }
    if(end<0){free(line);return runtime_error(p,p->line_numbers[index],"if block is missing ';'");}
    char err[512]={0};Value test=v_none();char *initial=trim_left(line);if(*initial=='?')initial++;
    if(!eval_expr(initial,p,p->line_numbers[index],&test,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}
    int take=is_truthy(&test);value_free(&test);
    size_t body_start=index+1;int sep=find_if_separator(p,body_start,(size_t)end);
    if(take){Flow bf=exec_range(p,body_start,(size_t)sep);free(line);return flow_skip_to(bf,(size_t)end+1);}
    while(sep<(int)end){
        char *q=dup_s(p->lines[sep]);if(!q){free(line);return runtime_error(p,p->line_numbers[sep],"out of memory parsing branch");}
        char *h=trim_left(q);trim_right(h);
        if(*h!=':'){free(q);break;}
        free(q);
        int branch_take=0;char *inline_cmd=NULL;
        if(!parse_branch_header(p,(size_t)sep,&branch_take,&inline_cmd)){free(line);free(inline_cmd);return flow_make(FLOW_ERROR);}
        size_t branch_start=(size_t)sep+1;int next=find_if_separator(p,branch_start,(size_t)end);
        if(branch_take){
            if(inline_cmd){Flow inline_flow=exec_statement_text(p,(size_t)sep,inline_cmd);free(inline_cmd);if(inline_flow.code!=FLOW_NORMAL){free(line);return inline_flow;}}
            else free(inline_cmd);
            Flow bf=exec_range(p,branch_start,(size_t)next);free(line);return flow_skip_to(bf,(size_t)end+1);
        }
        free(inline_cmd);sep=next;
    }
    free(line);return flow_skip_to(f,(size_t)end+1);
}
static void sleep_seconds(double secs) {
    if(secs<=0)return;
#ifdef _WIN32
    if(secs>2147483.0)secs=2147483.0;Sleep((DWORD)(secs*1000.0));
#else
    struct timespec ts;ts.tv_sec=(time_t)secs;ts.tv_nsec=(long)((secs-(double)ts.tv_sec)*1000000000.0);while(nanosleep(&ts,&ts)==-1&&errno==EINTR){}
#endif
}
static int input_string_valid(const char *s,char type) {
    size_t n=strlen(s);if(type=='L'&&n!=1)return 0;
    for(size_t i=0;i<n;i++){
        unsigned char c=(unsigned char)s[i];
        if(type=='L'&&!isalpha(c))return 0;
        if(type=='W'&&!isalpha(c))return 0;
        if(type=='E'&&(!isalpha(c)||!islower(c)))return 0;
        if(type=='U'&&(!isalpha(c)||!isupper(c)))return 0;
        if(type=='A'&&!(isalpha(c)||isspace(c)))return 0;
        if(type=='P'&&!(isalnum(c)||isspace(c)))return 0;
    }
    return 1;
}
static int handle_input(Program *p,size_t index,char *text) {
    char *s=trim_left(text+1);char name[256];size_t n=0;while(ident_char(*s)&&n+1<sizeof(name))name[n++]=*s++;name[n]='\0';
    if(!n||!ident_start(name[0])){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"K expects a variable name, e.g. K user \"Name: \"");return 0;}
    s=trim_left(s);char prompt[1024]="";char type=0;
    if(*s=='\''||*s=='"'){
        const char *rest=NULL;Value v=v_none();char err[512]={0};if(!eval_prefix(s,p,p->line_numbers[index],&v,&rest,err,sizeof(err))){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",err);return 0;}char*q=value_string(&v);if(q){snprintf(prompt,sizeof(prompt),"%s",q);free(q);}value_free(&v);s=trim_left((char*)rest);
    }
    if(*s && strchr("IFNLWEUAP",*s) && !s[1])type=*s;
    else if(*s && strchr("IFNLWEUAP",*s) && isspace((unsigned char)s[1]) && !*trim_left(s+1))type=*s;
    if(*prompt){fputs(prompt,stdout);fflush(stdout);}
    char *buf=NULL;size_t len=0,cap=0;int ch;while((ch=getchar())!=EOF&&ch!='\n'){if(ch=='\r')continue;if(!append_char(&buf,&len,&cap,(char)ch)){free(buf);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"out of memory reading input");return 0;}}
    if(!buf)buf=dup_s("");if(!buf)return 0;Value v=v_none();
    if(type=='I'||type=='F'||type=='N'){
        char *e=NULL;errno=0;double x=strtod(buf,&e);while(e&&isspace((unsigned char)*e))e++;int valid=e!=buf&&e&&!*e&&!errno&&(type!='I'||x==trunc(x));
        if(!valid){x=0.0;diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_WARNING,"invalid numeric input; using default %s",type=='F'?"0.0":"0");}
        v=v_num(type=='I'?trunc(x):x,type=='I'||(valid&&strchr(buf,'.')==NULL&&strchr(buf,'e')==NULL&&strchr(buf,'E')==NULL));
    } else {
        if(type && !input_string_valid(buf,type)){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_WARNING,"input doesn't match type %c; using an empty string",type);buf[0]='\0';}
        v=v_text(V_STRING,buf);
    }
    free(buf);if(!env_set(name,&v)){value_free(&v);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"out of memory storing input");return 0;}value_free(&v);return 1;
}
static int handle_assign(Program *p,size_t index,char *lhs,char *rhs,int global) {
    char *l=trim_left(lhs);trim_right(l);rhs=trim_left(rhs);Value value=v_none();char err[512]={0};
    char *br=strchr(l,'[');
    if(br){char *close=strrchr(br,']');if(!close||close[1]){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"invalid indexed assignment target");return 0;}char *idxtext=dup_n(br+1,(size_t)(close-br-1));if(!idxtext)return 0;*br='\0';char *name=trim_left(l);trim_right(name);Value *container=env_get(name);if(!container){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"unknown variable '%s'",name);free(idxtext);return 0;}Value ix=v_none();if(!eval_expr(idxtext,p,p->line_numbers[index],&ix,err,sizeof(err))){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",err);free(idxtext);return 0;}free(idxtext);if(!eval_expr(rhs,p,p->line_numbers[index],&value,err,sizeof(err))){value_free(&ix);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",err);return 0;}Parser fake;memset(&fake,0,sizeof(fake));if(!set_index_value(container,&ix,&value,&fake)){value_free(&ix);value_free(&value);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",fake.error[0]?fake.error:"could not assign item");return 0;}value_free(&ix);value_free(&value);return 1;}
    if(!eval_expr(rhs,p,p->line_numbers[index],&value,err,sizeof(err))){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",err);return 0;}
    int ok=global?env_set_global(l,&value):env_set(l,&value);value_free(&value);if(!ok){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"out of memory storing variable");return 0;}return 1;
}
static int handle_add_assign(Program *p, size_t index, char *text) {
    const char *cursor = text + 1;
    while (isspace((unsigned char)*cursor)) cursor++;
    char *name = NULL;
    if (*cursor == '\'' || *cursor == '"') {
        Parser ps; memset(&ps, 0, sizeof(ps)); ps.cursor = cursor; ps.program = p; ps.line_number = p->line_numbers[index];
        if (!read_string_literal(&ps, &name)) { (void)runtime_error(p, p->line_numbers[index], ps.error); return 0; }
        cursor = ps.cursor;
    } else {
        Parser ps; memset(&ps, 0, sizeof(ps)); ps.cursor = cursor; ps.program = p; ps.line_number = p->line_numbers[index];
        if (!parse_identifier_text(&ps, &name)) { (void)runtime_error(p, p->line_numbers[index], "A expects a variable name, e.g. A\"x\"+5"); return 0; }
        cursor = ps.cursor;
    }
    Value *old = env_get(name);
    if (!old) { (void)runtime_error(p, p->line_numbers[index], "unknown variable in A assignment"); free(name); return 0; }
    Value delta = v_none(); char err[512] = {0};
    if (!eval_expr(cursor, p, p->line_numbers[index], &delta, err, sizeof(err))) {
        runtime_error(p, p->line_numbers[index], err); free(name); return 0;
    }
    Parser fake; memset(&fake, 0, sizeof(fake));
    Value result = v_none();
    if (!binary_apply(&fake, "+", old, &delta, &result)) {
        runtime_error(p, p->line_numbers[index], fake.error[0] ? fake.error : "invalid A operation");
        free(name); value_free(&delta); return 0;
    }
    int ok = env_set(name, &result);
    free(name); value_free(&delta); value_free(&result);
    if (!ok) { runtime_error(p, p->line_numbers[index], "could not update variable"); return 0; }
    return 1;
}
static int handle_replace(Program*p,size_t index,char*text) {
    const char *rest=NULL;char err[512]={0};Value nv=v_none(),oldv=v_none(),newv=v_none();
    if(!eval_prefix(text+1,p,p->line_numbers[index],&nv,&rest,err,sizeof(err))){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"%s",err);return 0;}if(!eval_prefix(rest,p,p->line_numbers[index],&oldv,&rest,err,sizeof(err))||!eval_prefix(rest,p,p->line_numbers[index],&newv,&rest,err,sizeof(err))){value_free(&nv);value_free(&oldv);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"S expects target, old text, and new text, e.g. S\"name\"\"old\"\"new\"");return 0;}
    char*name=value_string(&nv);char*old=value_string(&oldv);char*newt=value_string(&newv);value_free(&nv);value_free(&oldv);value_free(&newv);if(!name||!old||!newt){free(name);free(old);free(newt);return 0;}Value*target=env_get(name);if(!target||target->type!=V_STRING){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"S target '%s' must be a string variable",name);free(name);free(old);free(newt);return 0;}if(!*old){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_WARNING,"S ignored an empty search string");free(name);free(old);free(newt);return 1;}
    const char*src=target->text?target->text:"";char*out=NULL;size_t len=0,cap=0,oldlen=strlen(old);while(*src){const char*hit=strstr(src,old);if(!hit){if(!append_text(&out,&len,&cap,src))goto repl_oom;break;}char *prefix=dup_n(src,(size_t)(hit-src));if(!prefix)goto repl_oom;int apok=append_text(&out,&len,&cap,prefix);free(prefix);if(!apok)goto repl_oom;if(!append_text(&out,&len,&cap,newt))goto repl_oom;src=hit+oldlen;}free(target->text);target->text=out?out:dup_s("");free(name);free(old);free(newt);return target->text!=NULL;
repl_oom: free(out);free(name);free(old);free(newt);diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_ERROR,"out of memory replacing text");return 0;
}
static Flow exec_while(Program*p,size_t index,size_t limit) {
    Flow f=flow_make(FLOW_NORMAL);int end=find_loop_end(p,index,limit);if(end>=(int)limit)return runtime_error(p,p->line_numbers[index],"loop is missing '&'");char*header=dup_s(p->lines[index]);strip_comment(header);char*cond=trim_left(header)+1;size_t iterations=0;
    for(;;){char err[512]={0};Value test=v_none();if(!eval_expr(cond,p,p->line_numbers[index],&test,err,sizeof(err))){free(header);return runtime_error(p,p->line_numbers[index],err);}int yes=is_truthy(&test);value_free(&test);if(!yes)break;if(++iterations>10000000){free(header);return runtime_error(p,p->line_numbers[index],"loop exceeded 10,000,000 iterations");}f=exec_range(p,index+1,(size_t)end);if(f.code!=FLOW_NORMAL){free(header);return f;}if(g_should_quit){free(header);return flow_make(FLOW_QUIT);}}
    free(header);return flow_skip_to(f,(size_t)end+1);
}
static char *take_header_token(char **cursor) {
    char *p = *cursor;
    while (isspace((unsigned char)*p)) p++;
    if (!*p) { *cursor = p; return NULL; }
    char *start = p;
    char quote = 0;
    int escaped = 0;
    int depth = 0;
    while (*p) {
        if (quote) {
            if (escaped) escaped = 0;
            else if (*p == '\\') escaped = 1;
            else if (*p == quote) quote = 0;
        } else if (*p == '\'' || *p == '"') {
            quote = *p;
        } else if (*p == '(' || *p == '[' || *p == '{') {
            depth++;
        } else if ((*p == ')' || *p == ']' || *p == '}') && depth > 0) {
            depth--;
        } else if (isspace((unsigned char)*p) && depth == 0) {
            break;
        }
        p++;
    }
    char *token = dup_n(start, (size_t)(p - start));
    while (isspace((unsigned char)*p)) p++;
    *cursor = p;
    return token;
}

static int eval_for_bound(Program *p, size_t index, const char *text, Value *out) {
    char err[512] = {0};
    if (!text || !eval_expr(text, p, p->line_numbers[index], out, err, sizeof(err))) {
        diagnostic_at(p, p->line_numbers[index], VULPIN_STYLE_ERROR,
                      "%s", err[0] ? err : "O syntax: O variable start stop [step]");
        return 0;
    }
    return 1;
}

static Flow exec_for(Program *p, size_t index, size_t limit) {
    Flow f = flow_make(FLOW_NORMAL);
    int end = find_loop_end(p, index, limit);
    if (end >= (int)limit)
        return runtime_error(p, p->line_numbers[index], "for-range loop is missing '&'");

    char *line = dup_s(p->lines[index]);
    if (!line) return runtime_error(p, p->line_numbers[index], "out of memory reading for-range header");
    strip_comment(line);
    char *cursor = trim_left(line) + 1;
    while (isspace((unsigned char)*cursor)) cursor++;
    char *var_start = cursor;
    if (!ident_start(*cursor)) {
        free(line);
        return runtime_error(p, p->line_numbers[index], "O syntax: O variable start stop [step]");
    }
    cursor++;
    while (ident_char(*cursor)) cursor++;
    char *var = dup_n(var_start, (size_t)(cursor - var_start));
    char *start_text = take_header_token(&cursor);
    char *stop_text = take_header_token(&cursor);
    char *step_text = take_header_token(&cursor);
    int extra = take_header_token(&cursor) != NULL;
    free(line);
    if (!var || !start_text || !stop_text || extra) {
        free(var); free(start_text); free(stop_text); free(step_text);
        return runtime_error(p, p->line_numbers[index], "O syntax: O variable start stop [step]");
    }

    Value start_value = v_none(), stop_value = v_none(), step_value = v_num(1, 1);
    int ok = eval_for_bound(p, index, start_text, &start_value) &&
             eval_for_bound(p, index, stop_text, &stop_value) &&
             (!step_text || eval_for_bound(p, index, step_text, &step_value));
    free(start_text); free(stop_text); free(step_text);
    if (!ok) {
        value_free(&start_value); value_free(&stop_value); value_free(&step_value); free(var);
        return flow_make(FLOW_ERROR);
    }
    if (start_value.type != V_NUMBER || stop_value.type != V_NUMBER ||
        step_value.type != V_NUMBER || step_value.number == 0) {
        value_free(&start_value); value_free(&stop_value); value_free(&step_value); free(var);
        return runtime_error(p, p->line_numbers[index], "for-range bounds and step must be numbers; step cannot be zero");
    }

    double x = start_value.number, stop = stop_value.number, step = step_value.number;
    value_free(&start_value); value_free(&stop_value); value_free(&step_value);
    size_t iterations = 0;
    for (; step > 0 ? x < stop : x > stop; x += step) {
        if (++iterations > 10000000) { free(var); return runtime_error(p, p->line_numbers[index], "for-range exceeded 10,000,000 iterations"); }
        Value v = v_num(x, x == trunc(x));
        if (!env_set(var, &v)) { value_free(&v); free(var); return runtime_error(p, p->line_numbers[index], "could not assign for-range variable"); }
        value_free(&v);
        f = exec_range(p, index + 1, (size_t)end);
        if (f.code != FLOW_NORMAL) { free(var); return f; }
        if (g_should_quit) { free(var); return flow_make(FLOW_QUIT); }
    }
    free(var);
    return flow_skip_to(f, (size_t)end + 1);
}

static int switch_case_header(const char *s) {
    return s[0]=='V' && (s[1]=='\0' || isspace((unsigned char)s[1]) ||
                         s[1]=='"' || s[1]=='\'' || s[1]=='(');
}

static Flow exec_switch(Program *p, size_t index, size_t limit) {
    char *line = dup_s(p->lines[index]);
    if (!line) return runtime_error(p, p->line_numbers[index], "out of memory reading switch");
    strip_comment(line);
    Value switch_value = v_none();
    char err[512] = {0};
    if (!eval_expr(trim_left(line) + 1, p, p->line_numbers[index], &switch_value, err, sizeof(err))) {
        free(line);
        return runtime_error(p, p->line_numbers[index], err);
    }
    free(line);

    int end = -1;
    int nesting = 1;
    for (size_t i = index + 1; i < limit; ++i) {
        char *q = dup_s(p->lines[i]);
        if (!q) continue;
        strip_comment(q);
        char *t = trim_left(q);
        trim_right(t);
        if (t[0] == 'W' && (isspace((unsigned char)t[1]) || t[1] == '"' || t[1] == '\'')) {
            nesting++;
        } else if (strcmp(t, "Z") == 0) {
            nesting--;
            if (nesting == 0) {
                end = (int)i;
                free(q);
                break;
            }
        }
        free(q);
    }
    if (end < 0) {
        value_free(&switch_value);
        return runtime_error(p, p->line_numbers[index], "switch is missing Z");
    }

    int matched = -1;
    int default_case = -1;
    nesting = 0;
    for (size_t i = index + 1; i < (size_t)end; ++i) {
        char *q = dup_s(p->lines[i]);
        if (!q) continue;
        strip_comment(q);
        char *t = trim_left(q);
        trim_right(t);
        int is_case = switch_case_header(t);
        int is_default = strcmp(t, "N") == 0;

        if (t[0] == 'W' && (isspace((unsigned char)t[1]) || t[1] == '"' || t[1] == '\'')) {
            nesting++;
        } else if (strcmp(t, "Z") == 0 && nesting > 0) {
            nesting--;
        }

        if (nesting == 0 && is_default && default_case < 0) {
            default_case = (int)i;
        } else if (nesting == 0 && is_case && matched < 0) {
            Value case_value = v_none();
            if (!eval_expr(trim_left(t + 1), p, p->line_numbers[i], &case_value, err, sizeof(err))) {
                free(q);
                value_free(&switch_value);
                return runtime_error(p, p->line_numbers[i], err);
            }
            if (value_equal(&switch_value, &case_value)) matched = (int)i;
            value_free(&case_value);
        }
        free(q);
    }

    value_free(&switch_value);
    int chosen = matched >= 0 ? matched : default_case;
    if (chosen < 0) return flow_skip_to(flow_make(FLOW_NORMAL), (size_t)end + 1);

    size_t body_start = (size_t)chosen + 1;
    int branch_end = end;
    nesting = 0;
    for (size_t i = body_start; i < (size_t)end; ++i) {
        char *q = dup_s(p->lines[i]);
        if (!q) continue;
        strip_comment(q);
        char *t = trim_left(q);
        trim_right(t);
        if (t[0] == 'W' && (isspace((unsigned char)t[1]) || t[1] == '"' || t[1] == '\'')) {
            nesting++;
        } else if (strcmp(t, "Z") == 0 && nesting > 0) {
            nesting--;
        } else if (nesting == 0 && (switch_case_header(t) || strcmp(t, "N") == 0)) {
            branch_end = (int)i;
            free(q);
            break;
        }
        free(q);
    }

    Flow result = exec_range(p, body_start, (size_t)branch_end);
    return flow_skip_to(result, (size_t)end + 1);
}
static Flow exec_try(Program*p,size_t index,size_t limit) {
    int catch_i=-1,end=-1,depth=1;for(size_t i=index+1;i<limit;i++){char*q=dup_s(p->lines[i]);if(!q)continue;strip_comment(q);char*t=trim_left(q);trim_right(t);if(*t=='T'&&(t[1]=='\0'||isspace((unsigned char)t[1])))depth++;else if(strcmp(t,"Y")==0){if(--depth==0){end=(int)i;free(q);break;}}else if(*t=='C'&&depth==1&&catch_i<0)catch_i=(int)i;free(q);}if(end<0)return runtime_error(p,p->line_numbers[index],"try block is missing Y");if(catch_i<0)return runtime_error(p,p->line_numbers[index],"try block is missing C catch handler");
    g_runtime_error[0]='\0';g_suppress_errors++;Flow f=exec_range(p,index+1,(size_t)catch_i);g_suppress_errors--;
    if(f.code==FLOW_ERROR){flow_free(&f);char*q=dup_s(p->lines[catch_i]);char*t=trim_left(q);t++;t=trim_left(t);char*name=NULL;if(*t=='\''||*t=='"'){Parser pp;memset(&pp,0,sizeof(pp));pp.cursor=t;char*sv=NULL;if(read_string_literal(&pp,&sv)){name=sv;}}else if(ident_start(*t)){char*e=t;while(ident_char(*e))e++;name=dup_n(t,(size_t)(e-t));}if(!name)name=dup_s("err");Value evalue=v_text(V_STRING,g_runtime_error);(void)env_set(name,&evalue);value_free(&evalue);free(name);free(q);g_runtime_error[0]='\0';f=exec_range(p,(size_t)catch_i+1,(size_t)end);}
    if(f.code==FLOW_NORMAL){g_runtime_error[0]='\0';f=flow_skip_to(f,(size_t)end+1);}return f;
}
static char *strip_outer_spaces(const char *s){char*q=dup_s(s);if(!q)return NULL;char*t=trim_left(q);trim_right(t);if(t!=q)memmove(q,t,strlen(t)+1);return q;}
static int split_two_operands(char *s,char **a,char **b) {
    char *comma=NULL;char q=0;int esc=0,depth=0;for(char*p=s;*p;p++){if(q){if(esc)esc=0;else if(*p=='\\')esc=1;else if(*p==q)q=0;continue;}if(*p=='\''||*p=='"'){q=*p;continue;}if(*p=='('||*p=='['||*p=='{')depth++;else if((*p==')'||*p==']'||*p=='}')&&depth)depth--;else if(*p==','&&depth==0){comma=p;break;}}
    if(comma){*comma='\0';*a=trim_left(s);trim_right(*a);*b=trim_left(comma+1);trim_right(*b);return **a&&**b;}
    char*p=s;while(*p&&!isspace((unsigned char)*p))p++;if(!*p)return 0;*p++='\0';*a=trim_left(s);*b=trim_left(p);trim_right(*a);trim_right(*b);return **a&&**b;
}
static Flow exec_vasm(Program*p,size_t index,char*line,int *handled) {
    Flow f=flow_make(FLOW_NORMAL);*handled=0;char*s=trim_left(line);char*end=s;while(*end&&!isspace((unsigned char)*end))end++;char*rest=end;while(isspace((unsigned char)*rest))rest++;char word[32];size_t wn=(size_t)(end-s);if(wn==0||wn>=sizeof(word))return f;memcpy(word,s,wn);word[wn]='\0';
    const char *op=word;
    if(strcmp(word,"m")==0)op="mov";else if(strcmp(word,"a")==0)op="add";else if(strcmp(word,"s")==0)op="sub";else if(strcmp(word,"u")==0)op="mul";else if(strcmp(word,"d")==0)op="div";else if(strcmp(word,"i")==0)op="inc";else if(strcmp(word,"e")==0)op="dec";else if(strcmp(word,"c")==0)op="cmp";else if(strcmp(word,"j")==0)op="jmp";else if(strcmp(word,"z")==0)op="jz";else if(strcmp(word,"n")==0)op="nop";else if(strcmp(word,"p")==0)op="push";else if(strcmp(word,"o")==0)op="pop";else if(strcmp(word,"r")==0)op="ret";else if(strcmp(word,"x")==0)op="xor";else if(strcmp(word,"t")==0)op="test";else if(strcmp(word,"h")==0)op="syscall";
    int known=0;const char*words[]={"mov","add","sub","mul","div","inc","dec","cmp","jmp","jz","je","jne","jnz","nop","push","pop","ret","xor","test","syscall"};for(size_t i=0;i<sizeof(words)/sizeof(words[0]);i++)if(strcmp(op,words[i])==0)known=1;if(!known)return f;
    /* The o shorthand with a directly adjacent string is a command literal, not POP. */
    if((strcmp(word,"o")==0||strcmp(word,"os")==0) && (*rest=='\''||*rest=='"'||*rest=='('))return f;
    *handled=1;
    if(strcmp(op,"nop")==0)return f;
    if(strcmp(op,"ret")==0)return flow_return(v_none());
    if(strcmp(op,"jmp")==0){if(!*rest)return runtime_error(p,p->line_numbers[index],"jmp expects a label");return flow_jump(rest);}
    if(strcmp(op,"je")==0||strcmp(op,"jne")==0||strcmp(op,"jz")==0||strcmp(op,"jnz")==0){int go=0;if(strcmp(op,"je")==0)go=g_cmp_flag==0;else if(strcmp(op,"jne")==0)go=g_cmp_flag!=0;else if(strcmp(op,"jz")==0)go=g_zero_flag;else go=!g_zero_flag;if(go)return flow_jump(rest);return f;}
    if(strcmp(op,"syscall")==0){diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_WARNING,"raw Vasm syscalls are not portable in the C runtime; use a Vulpin builtin instead");return f;}
    if(strcmp(op,"push")==0){Value v=v_none();char err[512]={0};if(!eval_expr(rest,p,p->line_numbers[index],&v,err,sizeof(err)))return runtime_error(p,p->line_numbers[index],err);if(g_vasm_stack_count>=sizeof(g_vasm_stack)/sizeof(g_vasm_stack[0])){value_free(&v);return runtime_error(p,p->line_numbers[index],"Vasm stack overflow");}g_vasm_stack[g_vasm_stack_count++].value=v;return f;}
    if(strcmp(op,"pop")==0){char*name=trim_left(rest);if(!ident_start(*name))return runtime_error(p,p->line_numbers[index],"pop expects a destination register");if(!g_vasm_stack_count)return runtime_error(p,p->line_numbers[index],"Vasm stack underflow");Value v=g_vasm_stack[--g_vasm_stack_count].value;g_vasm_stack[g_vasm_stack_count].value=v_none();if(!env_set(name,&v)){value_free(&v);return runtime_error(p,p->line_numbers[index],"could not assign pop result");}value_free(&v);return f;}
    char *a=NULL,*b=NULL;
    if(strcmp(op,"inc")==0||strcmp(op,"dec")==0){char*name=trim_left(rest);trim_right(name);Value*old=env_get(name);if(!old||(old->type!=V_NUMBER&&old->type!=V_BOOL))return runtime_error(p,p->line_numbers[index],"inc/dec expects an initialized numeric register");Value one=v_num(1,1),r=v_none();Parser fp;memset(&fp,0,sizeof(fp));if(!binary_apply(&fp,strcmp(op,"inc")==0?"+":"-",old,&one,&r))return runtime_error(p,p->line_numbers[index],fp.error);int ok=env_set(name,&r);value_free(&r);if(!ok)return runtime_error(p,p->line_numbers[index],"could not update register");return f;}
    if(!split_two_operands(rest,&a,&b)){return runtime_error(p,p->line_numbers[index],"Vasm instruction expects two operands");}
    if(strcmp(op,"mov")==0){Value v=v_none();char err[512]={0};if(!eval_expr(b,p,p->line_numbers[index],&v,err,sizeof(err)))return runtime_error(p,p->line_numbers[index],err);if(!env_set(a,&v)){value_free(&v);return runtime_error(p,p->line_numbers[index],"could not assign register");}value_free(&v);return f;}
    Value av=v_none(),bv=v_none();char err[512]={0};if(!eval_expr(a,p,p->line_numbers[index],&av,err,sizeof(err)))return runtime_error(p,p->line_numbers[index],err);if(!eval_expr(b,p,p->line_numbers[index],&bv,err,sizeof(err))){value_free(&av);return runtime_error(p,p->line_numbers[index],err);}
    if(strcmp(op,"cmp")==0){if((av.type==V_NUMBER||av.type==V_BOOL)&&(bv.type==V_NUMBER||bv.type==V_BOOL))g_cmp_flag=av.number<bv.number?-1:(av.number>bv.number?1:0);else g_cmp_flag=value_equal(&av,&bv)?0:1;g_zero_flag=(g_cmp_flag==0);value_free(&av);value_free(&bv);return f;}
    Value r=v_none();Parser fp;memset(&fp,0,sizeof(fp));const char*binop=strcmp(op,"add")==0?"+":strcmp(op,"sub")==0?"-":strcmp(op,"mul")==0?"*":strcmp(op,"div")==0?"/":strcmp(op,"xor")==0?"xor":"test";
    if(strcmp(op,"xor")==0||strcmp(op,"test")==0){if((av.type!=V_NUMBER&&av.type!=V_BOOL)||(bv.type!=V_NUMBER&&bv.type!=V_BOOL)){value_free(&av);value_free(&bv);return runtime_error(p,p->line_numbers[index],"Vasm bitwise operations require numbers");}long x=(long)av.number,y=(long)bv.number;long z=strcmp(op,"xor")==0?(x^y):(x&y);if(strcmp(op,"test")==0){g_zero_flag=z==0;value_free(&av);value_free(&bv);return f;}r=v_num((double)z,1);}
    else if(!binary_apply(&fp,binop,&av,&bv,&r)){value_free(&av);value_free(&bv);return runtime_error(p,p->line_numbers[index],fp.error);}
    g_zero_flag=(r.type==V_NUMBER||r.type==V_BOOL)?r.number==0:!is_truthy(&r);int ok=env_set(a,&r);value_free(&av);value_free(&bv);value_free(&r);if(!ok)return runtime_error(p,p->line_numbers[index],"could not assign Vasm result");return f;
}
static Flow exec_statement_text(Program*p,size_t index,char*text) {
    char *old=p->lines[index];p->lines[index]=text;Flow f=exec_statement(p,index,p->line_count);p->lines[index]=old;return f;
}
static Flow exec_statement(Program *p,size_t index,size_t limit) {
    Flow f=flow_make(FLOW_NORMAL);char *line=dup_s(p->lines[index]);if(!line)return runtime_error(p,p->line_numbers[index],"out of memory reading source line");strip_comment(line);trim_right(line);char*s=trim_left(line);if(!*s){free(line);return f;}
    if(g_debug)diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_DEBUG,"parse: %s",s);
    if(*s=='?' ){f=exec_if(p,index,limit);free(line);return f;}
    if(*s=='@'){f=exec_while(p,index,limit);free(line);return f;}
    if(*s=='O'&&(isspace((unsigned char)s[1])||ident_start(s[1]))){f=exec_for(p,index,limit);free(line);return f;}
    if(*s=='W'&&(isspace((unsigned char)s[1])||s[1]=='\''||s[1]=='"')){f=exec_switch(p,index,limit);free(line);return f;}
    if(*s=='T'&&(s[1]=='\0'||isspace((unsigned char)s[1]))){f=exec_try(p,index,limit);free(line);return f;}
    if(*s=='G'&&(s[1]=='\0'||isspace((unsigned char)s[1])||s[1]=='\''||s[1]=='"'||ident_start(s[1])||s[1]=='('||isdigit((unsigned char)s[1])||s[1]=='-'||s[1]=='$')){
        char err[512]={0};char *expr=trim_left(s+1);if(*expr&&top_level_char(expr,',')>=0){if(!invoke_comma_callables(expr,p,p->line_numbers[index],err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}free(line);return f;}
        Value v=v_none();if(!eval_expr(expr,p,p->line_numbers[index],&v,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}if(v.type==V_CALLABLE){int rc=system(v.text?v.text:"");if(rc==-1){value_free(&v);free(line);return runtime_error(p,p->line_numbers[index],"could not start shell command");}}else{char*out=value_string(&v);if(out){fputs(out,stdout);free(out);}fputc('\n',stdout);fflush(stdout);}value_free(&v);free(line);return f;
    }
    if(*s=='P'&&(s[1]=='\0'||isspace((unsigned char)s[1])||s[1]=='\''||s[1]=='"'||ident_start(s[1])||s[1]=='('||isdigit((unsigned char)s[1])||s[1]=='-'||s[1]=='$')){
        char err[512]={0};char*expr=trim_left(s+1);if(*expr&&top_level_char(expr,',')>=0){if(!invoke_comma_callables(expr,p,p->line_numbers[index],err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}free(line);return f;}Value v=v_none();if(!eval_expr(expr,p,p->line_numbers[index],&v,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}if(v.type==V_CALLABLE){int rc=system(v.text?v.text:"");if(rc==-1){value_free(&v);free(line);return runtime_error(p,p->line_numbers[index],"could not start shell command");}}else{char*out=value_string(&v);if(out){fputs(out,stdout);free(out);}fflush(stdout);}value_free(&v);free(line);return f;
    }
    if(*s=='K'&&s[1]&& (isspace((unsigned char)s[1])||ident_start(s[1]))){int ok=handle_input(p,index,s);free(line);return ok?f:flow_make(FLOW_ERROR);}
    if(*s=='U'&&(s[1]=='\''||s[1]=='"'||isspace((unsigned char)s[1]))){Value v=v_none();char err[512]={0};if(!eval_expr(trim_left(s+1),p,p->line_numbers[index],&v,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}char*name=value_string(&v);value_free(&v);int ok=name&&do_import(name,p,p->line_numbers[index]);free(name);free(line);if(!ok)return flow_make(FLOW_ERROR);return f;}
    if(*s=='A'&&(s[1]=='\''||s[1]=='"'||isspace((unsigned char)s[1]))){int ok=handle_add_assign(p,index,s);free(line);return ok?f:flow_make(FLOW_ERROR);}
    if(*s=='S'&&(s[1]=='\''||s[1]=='"'||isspace((unsigned char)s[1]))){int ok=handle_replace(p,index,s);free(line);return ok?f:flow_make(FLOW_ERROR);}
    if(*s=='D'&&(s[1]=='\''||s[1]=='"')){Value namev=v_none();char err[512]={0};if(!eval_expr(trim_left(s+1),p,p->line_numbers[index],&namev,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}char*name=value_string(&namev);value_free(&namev);int ok=name&&env_delete(name);if(!ok)diagnostic_at(p,p->line_numbers[index],VULPIN_STYLE_WARNING,"variable to delete was not found",name?name:"?");free(name);free(line);return f;}
    if(*s=='D'&&(isspace((unsigned char)s[1])||isdigit((unsigned char)s[1])||s[1]=='.'||s[1]=='-'||ident_start(s[1]))){Value v=v_none();char err[512]={0};if(!eval_expr(trim_left(s+1),p,p->line_numbers[index],&v,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}if(v.type!=V_NUMBER&&v.type!=V_BOOL){value_free(&v);free(line);return runtime_error(p,p->line_numbers[index],"D delay expects a numeric number of seconds; use D\"name\" to delete a variable");}sleep_seconds(v.number);value_free(&v);free(line);return f;}
    if(*s=='R'&&(s[1]=='\0'||isspace((unsigned char)s[1])||s[1]=='\''||s[1]=='"'||ident_start(s[1])||s[1]=='('||isdigit((unsigned char)s[1])||s[1]=='-'||s[1]=='$')){Value v=v_none();char err[512]={0};char*expr=trim_left(s+1);if(*expr&&!eval_expr(expr,p,p->line_numbers[index],&v,err,sizeof(err))){free(line);return runtime_error(p,p->line_numbers[index],err);}free(line);return flow_return(v);}
    if(*s=='Q'&&(s[1]=='\0'||isspace((unsigned char)s[1]))){g_should_quit=1;free(line);return flow_make(FLOW_QUIT);}
    if(*s=='J'&&isspace((unsigned char)s[1])){char*label=trim_left(s+1);trim_right(label);Flow j=flow_jump(label);free(line);return j;}
    if(*s=='L'&&isspace((unsigned char)s[1])){free(line);return f;}
    if(*s==':'||strcmp(s,";")==0||strcmp(s,"&")==0||strcmp(s,"~")==0||strcmp(s,"Z")==0||strcmp(s,"Y")==0||strcmp(s,"N")==0||(*s=='V'&&(s[1]=='\''||s[1]=='"'||isspace((unsigned char)s[1])))){free(line);return f;}
    if(*s=='l'&&isspace((unsigned char)s[1])){char*lhs=NULL,*rhs=NULL;char*after=trim_left(s+1);if(find_assignment_operator(after,&lhs,&rhs)){int ok=handle_assign(p,index,lhs,rhs,1);free(line);return ok?f:flow_make(FLOW_ERROR);}}
    {char *lhs=NULL,*rhs=NULL;if(find_assignment_operator(s,&lhs,&rhs)){int ok=handle_assign(p,index,lhs,rhs,0);free(line);return ok?f:flow_make(FLOW_ERROR);}}
    {int handled=0;Flow vf=exec_vasm(p,index,s,&handled);if(handled){free(line);return vf;}}
    {Value v=v_none();char err[512]={0};if(eval_expr(s,p,p->line_numbers[index],&v,err,sizeof(err))){if(v.type==V_CALLABLE){int rc=system(v.text?v.text:"");if(rc==-1){value_free(&v);free(line);return runtime_error(p,p->line_numbers[index],"could not start shell command");}}value_free(&v);free(line);return f;}free(line);return runtime_error(p,p->line_numbers[index],err[0]?err:"unknown statement");}
}

static void print_usage(FILE *out,const char *program) {
    vulpin_print_version(out);
    fprintf(out,"Usage: %s [options] <file.vul>\n",program);
    fprintf(out,"       %s version\n\n",program);
    fprintf(out,"Options:\n  --help, -h          Show this help\n  --version, -V       Show version\n  --debug             Show parser trace\n  --color=auto        Color diagnostics when supported (default)\n  --color=always      Force ANSI colors\n  --color=never       Disable colors\n\n");
    fprintf(out,"README syntax: G/P output, K input, A/S/D variables, F/R/~ functions,\n");
    fprintf(out,"U imports, collections, ?, @, O loops, W/V/N/Z switch, T/C/Y errors,\n");
    fprintf(out,"labels and jumps, string shortcuts, builtins, and portable Vasm simulation.\n");
    fprintf(out,"Shell commands run through the host shell; only run scripts you trust.\n");
}
void vulpin_print_version(FILE *stream);
static int run_file(const char *path) {
    Program *p=load_program(path);if(!p){vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"cannot open '%s': %s",path,strerror(errno));return 1;}
    if(!prepare_program(p)||!bind_program(p,"",0)){vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"could not prepare '%s'",path);return 1;}
    (void)load_plugins(p);Flow f=exec_range(p,0,p->line_count);int status=(f.code==FLOW_ERROR)?1:0;if(f.code==FLOW_JUMP){diagnostic_at(p,1,VULPIN_STYLE_ERROR,"unknown label '%s'",f.label?f.label:"");status=1;}flow_free(&f);return status;
}
static void cleanup(void) {
    for(size_t i=0;i<g_globals.count;i++){free(g_globals.vars[i].name);value_free(&g_globals.vars[i].value);}free(g_globals.vars);memset(&g_globals,0,sizeof(g_globals));
    for(size_t i=0;i<g_program_count;i++){Program*p=g_programs[i];if(!p)continue;for(size_t j=0;j<p->line_count;j++)free(p->lines[j]);free(p->lines);free(p->line_numbers);free(p->function_skip);free(p->function_end);for(size_t j=0;j<p->def_count;j++){free(p->defs[j].name);for(size_t k=0;k<p->defs[j].arg_count;k++)free(p->defs[j].args[k]);free(p->defs[j].args);}free(p->defs);free(p->path);free(p->module_name);free(p);}g_program_count=0;
    for(size_t i=0;i<g_binding_count;i++)free(g_bindings[i].name);
    for(size_t i=0;i<g_binding_count;i++){Function *fn=g_bindings[i].function;if(!fn)continue;int seen=0;for(size_t j=0;j<i;j++)if(g_bindings[j].function==fn)seen=1;if(!seen)free(fn);}
    free(g_bindings);g_bindings=NULL;g_binding_count=g_binding_capacity=0;
    for(size_t i=0;i<g_vasm_stack_count;i++)value_free(&g_vasm_stack[i].value);g_vasm_stack_count=0;
}
void vulpin_print_version(FILE *stream) {
    const char *nc=vulpin_style(stream,VULPIN_STYLE_INFO),*vc=vulpin_style(stream,VULPIN_STYLE_SUCCESS),*r=vulpin_style_reset(stream);
    fprintf(stream,"%sVulpin%s %s%s%s\n",nc,r,vc,VULPIN_VERSION,r);
}
int main(int argc,char **argv) {
    const char *file=NULL,*color="auto";int help=0,version=0;
    for(int i=1;i<argc;i++)if(strncmp(argv[i],"--color=",8)==0)color=argv[i]+8;
    if(!vulpin_set_color_mode(color)){vulpin_set_color_mode("auto");vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"invalid color mode '%s' (expected auto, always, or never)",color);return 2;}
    for(int i=1;i<argc;i++){
        const char*a=argv[i];if(strcmp(a,"--help")==0||strcmp(a,"-h")==0)help=1;
        else if(strcmp(a,"--version")==0||strcmp(a,"-V")==0||strcmp(a,"version")==0)version=1;
        else if(strcmp(a,"--debug")==0)g_debug=1;
        else if(strncmp(a,"--color=",8)==0){}
        else if(a[0]=='-'){vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"unknown option '%s'",a);vulpin_diagnostic(stderr,VULPIN_STYLE_TIP,"run 'vulpin --help' to see available options");return 2;}
        else if(!file)file=a;else{vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"only one input file can be specified");return 2;}
    }
    if(help&&version){vulpin_diagnostic(stderr,VULPIN_STYLE_ERROR,"choose either --help or --version");return 2;}
    if(version){vulpin_print_version(stdout);return 0;}if(help){print_usage(stdout,argc>0&&argv[0]?argv[0]:"vulpin");return 0;}
    if(!file){print_usage(stdout,argc>0&&argv[0]?argv[0]:"vulpin");return 2;}
    int status=run_file(file);cleanup();return status;
}
