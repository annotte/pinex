
#include "iso9660.h"
#include <string.h>
#include <mm.h>
#include <vga.h>

#define ISO_MAX_NODES 1024
#define ISO_BLOCK 2048

struct iso_node {
    bool used;
    u32 extent;
    u32 size;
    u8 flags;
    u32 parent;
};

struct iso_fs {
    struct block_device *bdev;
    u32 sector_size;
    u32 sectors_per_block;
    u8 *block_buf;
    struct iso_node nodes[ISO_MAX_NODES];
};

static u32 rd32le(const u8 *p) { return (u32)p[0]|((u32)p[1]<<8)|((u32)p[2]<<16)|((u32)p[3]<<24); }
static u32 rd32be(const u8 *p) { return ((u32)p[3])|((u32)p[2]<<8)|((u32)p[1]<<16)|((u32)p[0]<<24); }
static u32 iso733(const u8 *p) {
    u32 a = rd32le(p), b = rd32be(p + 4);
    return a ? a : b;
}
static struct iso_node *node_get(struct iso_fs *fs, u32 ino) {
    if (!fs || ino == 0 || ino > ISO_MAX_NODES || !fs->nodes[ino-1].used) return NULL;
    return &fs->nodes[ino-1];
}
static int node_alloc(struct iso_fs *fs, u32 extent, u32 size, u8 flags, u32 parent, u32 *out) {
    for (u32 i=0;i<ISO_MAX_NODES;i++) if (!fs->nodes[i].used) {
        fs->nodes[i].used=true; fs->nodes[i].extent=extent; fs->nodes[i].size=size; fs->nodes[i].flags=flags; fs->nodes[i].parent=parent; *out=i+1; return VFS_OK;
    }
    return VFS_ERR_FULL;
}
static int read_block(struct iso_fs *fs, u32 block) {
    return block_read(fs->bdev, (u64)block * fs->sectors_per_block, fs->sectors_per_block, fs->block_buf) == 0 ? VFS_OK : VFS_ERR_IO;
}
static void clean_name(const u8 *src, u8 len, char *dst, size_t cap) {
    size_t n = 0;
    for (u8 i=0;i<len && n+1<cap;i++) {
        char c=(char)src[i];
        if (c==';') break;
        if (c=='.' && i+1<len && src[i+1]==';') break;
        dst[n++]=c;
    }
    while (n && dst[n-1]==' ') n--;
    dst[n]=0;
}
static int scan_dir(struct vfs_inode *inode, const char *want, size_t wanted, size_t *out_ino, char *out_name, size_t cap) {
    struct iso_fs *fs=(struct iso_fs*)inode->mount->data;
    struct iso_node *dir=node_get(fs,inode->ino); if(!dir) return VFS_ERR_IO;
    u32 remaining=dir->size, block=dir->extent; size_t idx=0;
    while(remaining){
        if(read_block(fs,block++)<0) return VFS_ERR_IO;
        u32 pos=0; u32 lim=remaining<ISO_BLOCK?remaining:ISO_BLOCK;
        while(pos+1<lim){
            u8 len=fs->block_buf[pos];
            if(!len){ pos=((pos/ISO_BLOCK)+1)*ISO_BLOCK; break; }
            if(pos+len>ISO_BLOCK || pos+len>lim) break;
            const u8 *r=fs->block_buf+pos;
            u32 extent=iso733(r+2), sz=iso733(r+10); u8 flags=r[25], nl=r[32];
            if(nl && pos+33+nl<=ISO_BLOCK){
                char name[128]; clean_name(r+33,nl,name,sizeof(name));
                if(kstrcmp(name,".")==0 || kstrcmp(name,"..")==0){ pos+=len; continue; }
                if(want && kstrcmp(name,want)!=0){ pos+=len; continue; }
                if(!want && idx!=wanted){ idx++; pos+=len; continue; }
                if(want && idx>0){ /* find doesn't use positional index */ }
                u32 ino; int rr=node_alloc(fs,extent,sz,flags,inode->ino,&ino); if(rr<0)return rr;
                if (out_ino) *out_ino = ino;
                if (out_name && cap) {
                    kstrncpy(out_name, name, cap - 1);
                    out_name[cap - 1] = 0;
                }
                return VFS_OK;
            }
            pos+=len;
        }
        if(remaining>ISO_BLOCK) remaining-=ISO_BLOCK; else break;
    }
    return VFS_ERR_NOTFOUND;
}
/* The generic VFS readdir contract needs stable entry indices. */
static int iso_readdir(struct vfs_inode *inode, size_t entry, char *name, size_t *inode_out) {
    struct iso_fs *fs=(struct iso_fs*)inode->mount->data; struct iso_node *dir=node_get(fs,inode->ino); if(!dir)return VFS_ERR_IO;
    u32 remaining=dir->size, block=dir->extent; size_t idx=0;
    while(remaining){
        if (read_block(fs, block++) < 0) return VFS_ERR_IO;
        u32 pos=0, lim=remaining<ISO_BLOCK?remaining:ISO_BLOCK;
        while(pos+1<lim){u8 len=fs->block_buf[pos]; if(!len){pos=ISO_BLOCK;break;} if(pos+len>ISO_BLOCK||pos+len>lim)break; const u8*r=fs->block_buf+pos;u8 nl=r[32];u8 flags=r[25]; if(nl&&pos+33+nl<=ISO_BLOCK){char nm[128];clean_name(r+33,nl,nm,sizeof(nm));if(kstrcmp(nm,".")&&kstrcmp(nm,"..")){if(idx++==entry){u32 ino;int rr=node_alloc(fs,iso733(r+2),iso733(r+10),flags,inode->ino,&ino);if(rr<0)return rr;kstrncpy(name,nm,VFS_MAX_NAME-1);name[VFS_MAX_NAME-1]=0;*inode_out=ino;return VFS_OK;}}}pos+=len;}
        if(remaining>ISO_BLOCK)remaining-=ISO_BLOCK;else break;
    }return VFS_ERR_NOTFOUND;
}
static int iso_find(struct vfs_inode *inode,const char*name,size_t*ino){return scan_dir(inode,name,0,ino,NULL,0);}
static int iso_read(struct vfs_inode*inode,void*buf,size_t size,size_t offset){
    struct iso_fs*fs=(struct iso_fs*)inode->mount->data; struct iso_node*n=node_get(fs,inode->ino); if(!n)return VFS_ERR_IO; if(inode->mode&VFS_TYPE_DIR)return VFS_ERR_ISDIR; if((u64)offset>=inode->size)return 0; if((u64)offset+size>inode->size)size=(size_t)(inode->size-offset);
    size_t done=0; while(done<size){u32 blk=n->extent+(u32)((offset+done)/ISO_BLOCK);u32 off=(u32)((offset+done)%ISO_BLOCK);if(read_block(fs,blk)<0)return done?(int)done:VFS_ERR_IO;size_t take=ISO_BLOCK-off;if(take>size-done)take=size-done;kmemcpy((u8*)buf+done,fs->block_buf+off,take);done+=take;}return (int)done;
}
static struct vfs_inode_ops iso_dir_ops={.read=NULL,.write=NULL,.readdir=iso_readdir,.find=iso_find};
static struct vfs_inode_ops iso_file_ops={.read=iso_read,.write=NULL,.readdir=NULL,.find=NULL};
int iso9660_load_inode(struct vfs_mount*mount,u32 ino,struct vfs_inode**out){struct iso_fs*fs=(struct iso_fs*)mount->data;struct iso_node*n=node_get(fs,ino);if(!n||!out)return VFS_ERR_NOTFOUND;struct vfs_inode*v=(struct vfs_inode*)kmalloc(sizeof(*v));if(!v)return VFS_ERR_NOMEM;kmemset(v,0,sizeof(*v));v->ino=ino;v->size=n->size;v->mode=(n->flags&2)?(VFS_TYPE_DIR|VFS_PERM_R|VFS_PERM_X):(VFS_TYPE_REG|VFS_PERM_R);v->mount=mount;v->data=n;v->ops=(v->mode&VFS_TYPE_DIR)?&iso_dir_ops:&iso_file_ops;*out=v;return VFS_OK;}
int iso9660_mount(struct vfs_mount*mount){if(!mount||!mount->block_dev)return VFS_ERR_INVAL;struct iso_fs*fs=(struct iso_fs*)kmalloc(sizeof(*fs));if(!fs)return VFS_ERR_NOMEM;kmemset(fs,0,sizeof(*fs));fs->bdev=mount->block_dev;fs->sector_size=fs->bdev->sector_size;if(ISO_BLOCK%fs->sector_size){kfree(fs);return VFS_ERR_NOTSUP;}fs->sectors_per_block=ISO_BLOCK/fs->sector_size;fs->block_buf=(u8*)kmalloc(ISO_BLOCK);if(!fs->block_buf){kfree(fs);return VFS_ERR_NOMEM;}u8 sec[ISO_BLOCK];if(block_read(fs->bdev,16*fs->sectors_per_block,fs->sectors_per_block,sec)!=0){kfree(fs->block_buf);kfree(fs);return VFS_ERR_IO;}if(kstrncmp((char*)sec+1,"CD001",5)!=0||sec[0]!=1){kfree(fs->block_buf);kfree(fs);return VFS_ERR_NOTFOUND;}u32 root_ino;if(node_alloc(fs,iso733(sec+156+2),iso733(sec+156+10),sec[156+25],0,&root_ino)<0){kfree(fs->block_buf);kfree(fs);return VFS_ERR_FULL;}if(root_ino!=1){kfree(fs->block_buf);kfree(fs);return VFS_ERR_FULL;}mount->data=fs;mount->read_only=true;vga_putln("[ISO9660] filesystem detected (read-only)",ATTR_DEFAULT);return VFS_OK;}
int iso9660_unmount(struct vfs_mount*mount){struct iso_fs*fs=mount?(struct iso_fs*)mount->data:NULL;if(fs){if(fs->block_buf)kfree(fs->block_buf);kfree(fs);}if(mount)mount->data=NULL;return VFS_OK;}
int iso9660_root(struct vfs_mount*mount,struct vfs_inode**inode){return iso9660_load_inode(mount,1,inode);}
struct vfs_fs_ops iso9660_fs_ops={.mount=iso9660_mount,.unmount=iso9660_unmount,.root=iso9660_root,.load_inode=iso9660_load_inode};
