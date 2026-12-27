/* Only the pinned settings panel save calls enter this adapter. The original
 * game_option_set truncated the file and queued even after a stream error.
 * Buffer its changed pairs, replace the complete ini once, then commit the app
 * ini. On failure never enqueue, and restore the game file if it was replaced.
 * Other host calls (including game_option_preview) are not redirected. */
typedef unsigned long SaveSize;
typedef struct { GearString key,value; int found; } SavePair;
typedef struct { SavePair *pairs; int count, failed; } SaveBatch;
extern SaveBatch menu_batch;
extern GearString game_ini72,app_ini72;
extern u8 app_loaded72, app_mutex72, game_mutex72;
extern void gear_lock_mutex(void *);
extern void gear_unlock_mutex(void *);
extern void gear_destroy_string(GearString *);
extern void menu_enqueue72(const GearString *,const GearString *);
extern _Bool stock_settings_save(void *);
extern void *ini_malloc(SaveSize);
extern void ini_free(void *);
extern void *ini_fopen(const char *,const char *);
extern int ini_close(int),ini_fclose(void *),ini_ferror(void *),ini_sync(int);
extern int ini_unlink(const char *),ini_rename(const char *,const char *);
extern int ini_open(const char *,int,...);
extern int *ini_errno(void);
extern int ini_access(const char *,int);
extern int ini_snprintf(char *,SaveSize,const char *,...);
extern SaveSize ini_strlen(const char *);
extern SaveSize ini_fread(char *,SaveSize,SaveSize,void *);
extern long ini_write(int,const char *,SaveSize);
extern int ini_memcmp(const void *,const void *,SaveSize);
extern unsigned long long gear_steady_now(void);
#define NCHANGES72 34 /* 33 host keys and DamageNumberStyle's burst flag */
void menu_stage72(const GearString *key,const GearString *value) {
    SaveBatch *b=&menu_batch;
    if (b->failed) return;
    if (!b->pairs) b->pairs=ini_malloc(NCHANGES72*sizeof(SavePair));
    if (!b->pairs || b->count>=NCHANGES72) { b->failed=1; return; }
    SavePair *p=&b->pairs[b->count++];
    *p=(SavePair){0};
    section_set_text(&p->key,row_string(key));
    section_set_text(&p->value,row_string(value));
}
static int writable72(const char *file) {
    return file && file[0] && (ini_access(file,2)==0 || *ini_errno()==2);
}
static int store72(int fd,const char *data,SaveSize len) {
    while (len) {
        long n=ini_write(fd,data,len);
        if (n<0 && *ini_errno()==4) continue;
        if (n<=0 || (SaveSize)n>len) return 0;
        len-=n; data+=n;
    }
    return 1;
}
static int line72(int fd,SavePair *item) {
    const char *key=row_string(&item->key),*value=row_string(&item->value);
    item->found=1;
    return store72(fd,key,ini_strlen(key)) && store72(fd," = ",3) &&
           store72(fd,value,ini_strlen(value)) && store72(fd,"\n",1);
}
static int copy72(int fd,const char *data,SaveSize len) {
    SaveBatch *b=&menu_batch;
    const char *end=data+len;
    while (data<end) {
        const char *tail=data;
        while (tail<end && *tail!='\n') {
            if (!*tail) return 0;
            ++tail;
        }
        const char *a=data,*z;
        while (a<tail && (*a==' ' || *a=='\t')) ++a;
        z=a;
        while (z<tail && *z!='=') ++z;
        SavePair *replace=0;
        if (z<tail && *a!='#') {
            while (z>a && (z[-1]==' ' || z[-1]=='\t' || z[-1]=='\r')) --z;
            for (int i=0;i<b->count;++i) {
                const char *k=row_string(&b->pairs[i].key);
                if ((SaveSize)(z-a)==ini_strlen(k) && !ini_memcmp(a,k,z-a)) {replace=b->pairs+i;break;}
            }
        }
        if (replace) {
            if (!line72(fd,replace)) return 0;
        } else if (!store72(fd,data,tail-data) || !store72(fd,"\n",1)) return 0;
        data=tail<end ? tail+1 : end;
    }
    for (int i=0;i<b->count;++i)
        if (!b->pairs[i].found && !line72(fd,b->pairs+i)) return 0;
    return 1;
}
static int prepare72(const char *path,const char *data,SaveSize len,int old) {
    int fd=ini_open(path,0xc1,0600); /* WRONLY|CREAT|EXCL, no clobber */
    if (fd<0) return 0;
    int done=(old ? store72(fd,data,len) : copy72(fd,data,len)) && !ini_sync(fd);
    if (ini_close(fd)) done=0;
    if (!done) ini_unlink(path);
    return done;
}
static int save_pair72(void *error) {
    enum { CAP=1048576 };
    const char *file=row_string(&game_ini72);
    if (!writable72(file)) return 0;
    char next[1024],old[1024];
    unsigned long long token=gear_steady_now();
    if ((u32)ini_snprintf(next,sizeof(next),"%s.72-%llx.new",file,token)>=sizeof(next) ||
        (u32)ini_snprintf(old,sizeof(old),"%s.72-%llx.old",file,token)>=sizeof(old)) return 0;
    char *data=ini_malloc(CAP+1);
    if (!data) return 0;
    SaveSize len=0;
    int valid=0,has_old=0,keep=0,committed=0;
    void *in=ini_fopen(file,"rb");
    if (in) {
        len=ini_fread(data,1,CAP+1,in);
        valid=len<=CAP && !ini_ferror(in);
        if (ini_fclose(in)) valid=0;
        has_old=1;
    } else if (*ini_errno()==2) valid=1;
    if (valid && (!has_old || prepare72(old,data,len,1))) {
        if (prepare72(next,data,len,0)) {
            if (ini_rename(next,file)) ini_unlink(next);
            else {
                committed=stock_settings_save(error);
                if (!committed) {
                    if (has_old) keep=ini_rename(old,file)!=0;
                    else ini_unlink(file);
                }
            }
        }
        /* A failed rollback retains the original, never deletes the only copy. */
        if (has_old && !keep) ini_unlink(old);
    }
    ini_free(data);
    return committed;
}
_Bool menu_commit72(void *error) {
    SaveBatch *b=&menu_batch;
    int ok=!b->failed && writable72(row_string(&app_ini72));
    if (ok && b->count) {
        gear_lock_mutex(&game_mutex72);
        ok=save_pair72(error);
        gear_unlock_mutex(&game_mutex72);
    } else if (ok) ok=stock_settings_save(error);
    if (!ok) {
        /* Discard the failed app ini cache. Preserve the panel draft for retry. */
        gear_lock_mutex(&app_mutex72);
        app_loaded72=0;
        gear_unlock_mutex(&app_mutex72);
    }
    for (int i=0;i<b->count;++i) {
        SavePair *p=&b->pairs[i];
        if (ok) menu_enqueue72(&p->key,&p->value);
        gear_destroy_string(&p->key);
        gear_destroy_string(&p->value);
    }
    ini_free(b->pairs);
    *b=(SaveBatch){0};
    return ok;
}

/* This load site is exclusively [Interface] Updates. Older Gear releases
 * used never. Honor it in the panel just as the Android updater does. */
extern GearString ini_setting(const char *,const char *,const GearString *);
extern int ini_casecmp(const char *,const char *);
extern _Bool ini_boolean(const char *,const char *,_Bool);
_Bool menu_updates72(const char *section,const char *key,_Bool fallback) {
    GearString empty={0}, value=ini_setting(section,key,&empty);
    int never=!ini_casecmp(row_string(&value),"never");
    gear_destroy_string(&value);
    return !never && ini_boolean(section,key,fallback);
}
