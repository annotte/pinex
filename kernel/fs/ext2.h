

#ifndef EXT2_H
#define EXT2_H

#include "vfs.h"
#include <block.h>
#include <block.h>

#define EXT2_SUPERBLOCK_OFFSET    1024
#define EXT2_BLOCK_SIZE_SHIFT     10    
#define EXT2_INODE_SIZE           128   

#define EXT2_SUPER_MAGIC          0xEF53

#define EXT2_S_IFMT             0xF000
#define EXT2_S_IFSOCK             0xC000
#define EXT2_S_IFLNK              0xA000
#define EXT2_S_IFREG              0x8000
#define EXT2_S_IFBLK              0x6000
#define EXT2_S_IFDIR              0x4000
#define EXT2_S_IFCHR              0x2000
#define EXT2_S_IFIFO              0x1000

#define EXT2_S_ISUID              0x0800
#define EXT2_S_ISGID              0x0400
#define EXT2_S_ISVTX              0x0200
#define EXT2_S_IRUSR              0x0100
#define EXT2_S_IWUSR              0x0080
#define EXT2_S_IXUSR              0x0040
#define EXT2_S_IRGRP              0x0020
#define EXT2_S_IWGRP              0x0010
#define EXT2_S_IXGRP              0x0008
#define EXT2_S_IROTH              0x0004
#define EXT2_S_IWOTH              0x0002
#define EXT2_S_IXOTH              0x0001

#define EXT2_BG_INODE_UNINIT      0x0001
#define EXT2_BG_BLOCK_UNINIT      0x0002
#define EXT2_BG_INODE_ZEROED      0x0004

struct ext2_superblock {
    u32 s_inodes_count;         
    u32 s_blocks_count;         
    u32 s_r_blocks_count;       
    u32 s_free_blocks_count;    
    u32 s_free_inodes_count;    
    u32 s_first_data_block;     
    u32 s_log_block_size;       
    u32 s_log_frag_size;        
    u32 s_blocks_per_group;     
    u32 s_frags_per_group;      
    u32 s_inodes_per_group;     
    u32 s_mtime;                
    u32 s_wtime;                
    u16 s_mnt_count;            
    u16 s_max_mnt_count;        
    u16 s_magic;                
    u16 s_state;                
    u16 s_errors;               
    u16 s_minor_rev_level;      
    u32 s_lastcheck;            
    u32 s_checkinterval;        
    u32 s_creator_os;           
    u32 s_rev_level;            
    u16 s_def_resuid;           
    u16 s_def_resgid;           
    u32 s_first_ino;            
    u16 s_inode_size;           
    u16 s_block_group_nr;       
    u32 s_feature_compat;       
    u32 s_feature_incompat;     
    u32 s_feature_ro_compat;    
    u8  s_uuid[16];             
    char s_volume_name[16];     
    char s_last_mounted[64];    
    u32 s_algorithm_usage;      
    u8  s_prealloc_blocks;      
    u8  s_prealloc_dir_blocks;  
    u16 s_reserved_gdt_blocks;  
    u8  s_journal_uuid[16];     
    u32 s_journal_inum;         
    u32 s_journal_dev;          
    u32 s_last_orphan;          
    u32 s_hash_seed[4];         
    u8  s_def_hash_version;     
    u8  s_jnl_backup_type;      
    u16 s_desc_size;            
    u32 s_default_mount_opts;   
    u32 s_first_meta_bg;        
    u32 s_mkfs_time;            
    u8  s_jnl_blocks[17 * 4];   
} __attribute__((packed));

struct ext2_block_group {
    u32 bg_block_bitmap;        
    u32 bg_inode_bitmap;        
    u32 bg_inode_table;         
    u16 bg_free_blocks_count;   
    u16 bg_free_inodes_count;   
    u16 bg_used_dirs_count;     
    u16 bg_pad;                 
    u32 bg_reserved[3];         
} __attribute__((packed));

struct ext2_inode {
    u16 i_mode;                 
    u16 i_uid;                  
    u32 i_size;                 
    u32 i_atime;                
    u32 i_ctime;                
    u32 i_mtime;                
    u32 i_dtime;                
    u16 i_gid;                  
    u16 i_links_count;          
    u32 i_blocks;               
    u32 i_flags;                
    u32 i_osd1;                 
    u32 i_block[15];            
    u32 i_generation;           
    u32 i_file_acl;             
    u32 i_dir_acl;              
    u32 i_faddr;                
    u8  i_osd2[12];             
} __attribute__((packed));

struct ext2_dir_entry {
    u32 inode;                  
    u32 rec_len;                
    u8  name_len;               
    u8  file_type;              
    char name[0];               
} __attribute__((packed));

struct ext2_dir_entry_2 {
    u32 inode;
    u32 rec_len;
    u16 name_len;
    char name[0];
} __attribute__((packed));

#define EXT2_FT_UNKNOWN         0
#define EXT2_FT_REG_FILE        1
#define EXT2_FT_DIR             2
#define EXT2_FT_CHRDEV          3
#define EXT2_FT_BLKDEV          4
#define EXT2_FT_FIFO            5
#define EXT2_FT_SOCK            6
#define EXT2_FT_SYMLINK         7

struct ext2_fs_data {
    struct ext2_superblock super;
    struct ext2_block_group *bg_desc;
    u32 block_size;
    u32 blocks_per_group;
    u32 inodes_per_group;
    u32 inode_size;
    u32 desc_per_block;
    u32 total_groups;
    u32 bgd_start;
    u32 bgd_blocks;
    u32 bitmap_bits;
    bool pinex_layout;
    bool pinex_legacy_layout;
    bool writable;
    void *block_buffer;
    struct block_device *bdev;
};

struct ext2_inode_data {
    struct ext2_inode inode;
    u32 inode_num;
    u32 block_cache[15];
};


extern struct vfs_fs_ops ext2_fs_ops;

int ext2_mount(struct vfs_mount *mount);
int ext2_unmount(struct vfs_mount *mount);
int ext2_root(struct vfs_mount *mount, struct vfs_inode **inode);

void ext2_set_block_dev(struct ext2_fs_data *fs, struct block_device *dev);

#endif
