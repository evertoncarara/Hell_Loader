#include <stdint.h>
#include "fat16.h"
#include "disk.h"
#include "file.h"
#include "key.h"
#include "sprintf.h"
#include "printf.h"
#include "linux.h"
#include "dos.h"
#include "doskey.h"
#include "more.h"


// To load above address 0x100000 (Enable A20 gate), data must be first loaded 
// to some memory area achievable in real mode, due to limitations of bios_extended_read_drive 
// and then copied to high memory area
#define HIGH_MEMORY         0x1000000
#define TEMP_LOAD_ADDR      0x20000     // 1000:0000 (segment 1)


// Commands
#define UNKNOWN     0
#define LS          1
#define CD          2    
#define RST         3        
#define MORE        4   
#define LINUX       5  
#define LOAD        6   
#define RUN         7    
#define DUMP        8   
#define DOS         9    
#define PWD         10    
#define HISTORY     11
#define CLEAR       12
#define MEM         13
#define GET_TIME    14
#define SET_TIME    15
#define MEM_WRITE   16
#define COPY        17 
#define MKDIR       18
#define RM          19
#define MV          20
        

// https://wiki.osdev.org/Detecting_Memory_(x86)#BIOS_Function:_INT_0x15,_EAX_=_0xE820
struct SMAP_entry_t {

	uint32_t BaseL;     // base address uint64_t
	uint32_t BaseH;
	uint32_t LengthL;   // length uint64_t
	uint32_t LengthH;
	uint32_t Type;      // entry Type
	uint32_t ACPI;      // extended

}__attribute__((packed)) ;



// Assembly functions on ldlib.asm
void bios_extended_read_drive(uint16_t lba_high, uint16_t lba_low, uint16_t n, uint16_t segment, uint16_t offset);
void cpu_reset();
int16_t get_mmap(struct SMAP_entry_t *smap, uint16_t entries);
void get_time(uint8_t *hour, uint8_t *minute, uint8_t *second);
void set_time(uint8_t hour, uint8_t minute, uint8_t second);



void mem_report() {
    struct SMAP_entry_t *smap = (struct SMAP_entry_t *)0x1000;
    int16_t entries;
    uint32_t total = 0;
    
    entries = get_mmap(smap, 20);
    
    if (entries < 0) {
        puts_("mem_report fail\n");
        return;    
    }
    
    puts_("Memory report\n");
    puts_("-------------\n");     
    for (uint16_t i = 0; i < entries; i++, smap++) {    
        if (smap->Type == 1)
            printf_("Type: USABLE   - ");
        else if (smap->Type == 2)
            printf_("Type: RESERVED - ");
        else
            printf_("Type: %X - ", smap->Type);
        
        printf_("[0x%X%X] - %d KiB (0x%X%X)\n", smap->BaseH, smap->BaseL, smap->LengthL/1024, smap->LengthH, smap->LengthL);
        
        if (smap->Type == 1)
            total += smap->LengthL;
    }
    printf_("Total USABLE: %d MiB\n\n", total / (1024*1024));
}


void prompt(char *current_dir_entry) {
    
    static unsigned int count = 0;
    
    //printf_("%d:\\%s> ",count++, current_dir_entry);
    printf_("%d:%s> ",count++, current_dir_entry);
    prompt_cursor();
}


uint16_t get_token(char *str, uint16_t n, char *token) {

    uint16_t i = 0;

    while(str[n] == ' ')    // Removes leading spaces
        n++;   
    
    while(str[n] != ' ' && str[n] != '\0') {
        token[i++] = str[n++];
    }

    token[i] = '\0';

    // Skip next spaces
    while(str[n] == ' ') 
        n++;

    return n;
}


void more(uint32_t addr, uint32_t fsize) {

    char *ptr = (char *)addr;
    char key;
    int32_t print_lines = LINES;
    
    if (fsize == 0)
        return;
    
    // Print one page
    more_init();

    do {
        
        if (print_lines == LINES)   // Print one page ?
            more_push(ptr);         // Saves the beginning of the page
               
        // Print lines
        while (print_lines > 0 && fsize > 0) {                       
            printf_("%c",*ptr);
            if (*ptr == '\n')
                print_lines--;   
        
            ptr++;
            if ((uint32_t)(ptr - addr) > fsize) { // End of file ?
                puts_("\n");
                return;
            }
        
        }
    
        key = getchar();
        
        // Naivigation
        switch(key) {                              
            
            // Advance one line
            case '\n':
            case 's': 
                print_lines = 1;        
            break;
            
            // Advance one page
            case 'd':
            case ' ':
                print_lines = LINES;    // Print one page
            break;
           
            // Return one page
            case 'a':
                if(more_top() > 1) {
                    more_pop();         // Remove the begin of the current page     
                    ptr = more_pop();   // Retrieves the begin of the previous page
                    print_lines = LINES;    // Print one page
                }
            break;
        };    
        
    } while (key != 'q');
    
    puts_("\n");
}


void time() {

    uint8_t hour, minute, second;
    get_time(&hour, &minute, &second);
    printf_("%X:%X:%X\n",hour, minute, second);
}



uint8_t get_command(char *cmd) {
    
    if (!strcmp_(cmd, "ls") || !strcmp_(cmd, "dir")) return LS;
    if (!strcmp_(cmd, "clear") || !strcmp_(cmd, "cls")) return CLEAR;
    if (!strcmp_(cmd, "cd"))        return CD;
    if (!strcmp_(cmd, "rst"))       return RST;
    if (!strcmp_(cmd, "more"))      return MORE;
    if (!strcmp_(cmd, "linux"))     return LINUX;
    if (!strcmp_(cmd, "load"))      return LOAD;
    if (!strcmp_(cmd, "run"))       return RUN;
    if (!strcmp_(cmd, "dump"))      return DUMP;
    if (!strcmp_(cmd, "dos"))       return DOS;
    if (!strcmp_(cmd, "pwd"))       return PWD;
    if (!strcmp_(cmd, "history"))   return HISTORY;
    if (!strcmp_(cmd, "mem"))       return MEM;
    if (!strcmp_(cmd, "time"))      return GET_TIME;
    if (!strcmp_(cmd, "stime"))     return SET_TIME;
    if (!strcmp_(cmd, "mwrite"))    return MEM_WRITE;
    if (!strcmp_(cmd, "cp") || !strcmp_(cmd, "copy"))   return COPY;
    if (!strcmp_(cmd, "md") || !strcmp_(cmd, "mkdir"))  return MKDIR;
    if (!strcmp_(cmd, "rm") || !strcmp_(cmd, "del"))    return RM;
    if (!strcmp_(cmd, "mv") || !strcmp_(cmd, "ren"))    return MV;
        
    return UNKNOWN;    
}



// String returned without '\n'
char *keyboard_read(char *str, uint32_t n) {
        
    int8_t scan_code;    
    uint32_t i = 0;
    
    while(1) {
        if (kbhit()) {        
            scan_code = get_key();
        
            if (scan_code > 0) {        // Key pressed                                               
                                
                switch(scan_code) {
                    case F1_KEY:
                        text_color();
                    break;
                    
                    case F2_KEY:
                        background_color();
                    break;
                    
                    case UP_KEY:
                    case DOWN_KEY:
                        clear_line();                    
                        strcpy_(str, doskey_read(scan_code));
                        puts_(str);
                        i = strlen_(str);
                    break;
                    
                    /*case LEFT_KEY:
                        if (i > 0) {
                            i--;
                            CURSOR-=2;
                        }                        
                    break;*/
                    
                    // Normal keys
                    default:
                        str[i] = ascii[scan_code];
                        printf_("%c", str[i]);                              
                               
                        show_cursor();
                        
                        if (str[i] == '\b') {   // Backspace ?
                            
                            if (i > 0)
                                i--;
                        }
                        else if (str[i] == '\n') {
                            str[i] = '\0';      // Removes ENTER
                            doskey_insert(str);
                            return str;
                        }
                        else if (i == (n - 2)) { // Buffer full ?
                            str[++i] = '\0';
                            puts_("\n");
                            return str;
                        }
                        else
                            i++;
                };
            }
        }
    }
}


void dump(uint32_t addr) {
    
    uint32_t c;
    int32_t i;
    uint8_t *ptr = (uint8_t *)addr;
    uint8_t *ptr0;              // Points the beginning of the current page
    uint8_t *ptr_char;
    char ad[10];
    uint8_t lines;              // Number of lines to print
    char key;
    const uint8_t bytes = 16;   // Number of bytes printed per line
    char target[20];            // Jump target address    
    char toggle = 0;            // Toggle between text or hex mode
        
    // Print page by page or line by line
    lines = LINES;
    ptr0 = ptr;         // ptr0 points the beginning of the current page
    do {
        
            
        for (;lines > 0; lines--) {
            // Print address        
            sprintf_(ad, "%X", ptr);
            if (strlen_(ad) < 8) {  // Pad address with 0
                puts_("[");            
                for (i = strlen_(ad); i < 8; i++)
                    puts_("0");
                printf_("%X]: ", ptr);
            } 
            else // 8 digits address
                printf_("[%X]: ", ptr);
            
            // Print bytes
            ptr_char = ptr;
            for (c = 0; c < bytes; c++) {
                printf_("%X ",*ptr);
                ptr++;        
            }

            // Print characters
            puts_(" |");
            for (c = 0; c < bytes; c++) {
                if (*ptr_char >= 32) // Printable character ?
                    printf_("%c",*ptr_char);
                else
                    puts_(".");
                ptr_char++;        
            }
            puts_("|");
            puts_("\n");
        }
        
        key = getchar();        
        
        // Naivigation
        switch(key) {        
            
            // Advance one line
            case 's':
            case '\n':   
                ptr0 += bytes;          // Set the next line as beginning of the current page
                ptr = ptr0 + (LINES - 1) * bytes;   // Set ptr at the address in the end of page
                CURSOR = (LINES - 1) * BYTES_LINE;  // Place the cursor on the last line of the page   
                scroll_up();                                                 
                lines = 1;              // Print a new line        
            break;
            
            // Return one line
            case 'w':
                ptr0 -= bytes;          // Set the previous line as beginning of the current page
                ptr = ptr0;             // Set ptr at the beginning of the current page
                CURSOR = 0;   
                scroll_down();                
                lines = 1;              // Print a new page
            break;
            
            // Advance one page
            case 'd':
            case ' ': 
                ptr0 += bytes * LINES;  // Advance to the beginning of the next page
                ptr = ptr0;             // Set ptr at the beginning of the current page
                CURSOR = 0;                
                lines = LINES;          // Print a new page
            break;           
            
            // Return one page
            case 'a':            
                ptr0 -= bytes * LINES;  // Return to the beginning of the previous page
                ptr = ptr0;             // Set ptr at the beginning of the current page
                CURSOR = 0;
                lines = LINES;          // Print a new page
            break;
            
            // Jump to address
            case 'j':
                CURSOR = (LINES - 1) * BYTES_LINE;  // Place the cursor on the last line of the page
                printf_("                                                                               \r");
                puts_(": Jump to ");
                keyboard_read(target, sizeof(target));
                ptr0 = ptr = (uint8_t *)atoi_(target);
                lines = LINES;                      // Print a new page
            break;
            
            // Toggle to text mode
            case 't':
                clear_screen();
                                
                if (toggle == 0) {                    
                                    
                    for (ptr_char = ptr0; CURSOR < LINES * BYTES_LINE; ptr_char++) 
                        printf_("%c", *ptr_char);
                    
                    lines = 0;
                }
                else {
                    ptr = ptr0;
                    lines = LINES;
                }
                    
                toggle = !toggle;
            break;
                           
        };
            
    
    } while(key != 'q');
    
    CURSOR = (LINES - 1) * BYTES_LINE; // Place the cursor on the last line of the page                
    puts_("\n");    
}


void mem_write(char *cmd_line) {

    uint8_t bytes[20], *ptr;
    uint16_t n = 0;
    char token[20];
    uint8_t i = 0;
   
    n = get_token(cmd_line, n, token);
    
    if (strlen_(token) == 0) {
        puts_("Sintax: mwrite <address> <bytes sequence>\n");
        return;
    }
    
    ptr = (uint8_t *)atoi_(token);
    
    do {
        n = get_token(cmd_line, n, token);        
        
        if (strlen_(token) == 0)
            break;
        
        bytes[i++] = atoi_(token);        
    } while(i < sizeof(bytes));
    
    if(i > 0)
        for(uint8_t j = 0; j < i; j++, ptr++) {
            *ptr = bytes[j];                     
            printf_("MEM[%X] = %X\n", (uint32_t)ptr, *ptr);
        }
    else
        puts_("Sintax: mwrite <address> <bytes sequence>\n");    
    

}


void stime(char *cmd_line) {
                
    uint8_t hour, minute, second;
    uint8_t n = 0;
    char token[5];
    
    n = get_token(cmd_line, n, token);
    hour = atoi_(token);
    
    if (strlen_(token) == 0) {
        puts_("Sintax: stime <hour> <minute> <second>\n");
        return;
    }
    
    n = get_token(cmd_line, n, token);
    minute = atoi_(token);
    
    if (strlen_(token) == 0) {
        puts_("Sintax: stime <hour> <minute> <second>\n");
        return;
    }
    
    n = get_token(cmd_line, n, token);
    second = atoi_(token);
    
    if (strlen_(token) == 0) {
        puts_("Sintax: stime <hour> <minute> <second>\n");
        return;
    }
    
    set_time(hour, minute, second);
    time(); 
}



void main() {
    
    // Assume bootstap is STILL loaded
    struct BPB *bpb = (struct BPB *)0x7C00; 
             
    // Assume FAT12 and root directory are STILL loaded after boot (they are stored successive)
    uint8_t *fat = (uint8_t *)FAT_ADDR; // Load from bootstap
    struct Root_Entry *current_dir_entry = (struct Root_Entry *)ROOT_DIR_ADDR; // Defined in bootloader.asm
    struct Root_Entry *file_entry;
    
    clear_screen();
    puts_("\t\t\t\t\t*** Wellcome to hell loader!!! ***\n\n");
                                                                                                                   
    time();
    puts_("\n");
    
    mem_report();


    
    uint16_t init_cluster, current_dir_cluster;
    void (*func_ptr)(void) = (void (*)(void))TEMP_LOAD_ADDR;
    char cmd_line[100];
    char linux_img[20], ramdiskfs[20];
    char token[100];
    uint32_t addr;
    char name[20];
    uint16_t n;
    char current_dir[20];
    current_dir[0] = '\0';
    
    // Copy/move files
    char src[50], dst[50];
    
    // Initialize command history buffer
    doskey_init();
    
    strcpy_(current_dir, "ROOT");   
    prompt(current_dir);
    current_dir_cluster = 0;
    
    /*** Move file test ***/
/*    strcpy_(src, "io.sys");
    strcpy_(dst, "flash2/fb/sb16");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "flash2/fb/sb16/io.sys");
    strcpy_(dst, "flash2/fb/io2.sys");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "flash2/fb/io2.sys");
    strcpy_(dst, "/");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "flash2/run.bat");
    strcpy_(dst, "./");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "flash2/xcopy.exe");
    strcpy_(dst, "./xcopy2.exe");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "flash2/fb/read.me");
    strcpy_(dst, "/read.me");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);  

    strcpy_(src, "/flash2/fb/go.bat");
    strcpy_(dst, "./flash2");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "./flash2/go.bat");
    strcpy_(dst, "./");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    // After tests, root contains 
    //      io2.sys
    //      run.bat
    //      xcopy2.exe
    //      read.me
    //      go.bat    
*/

    /*** Move directory test ***/
    /*strcpy_(src, "flash2");
    strcpy_(dst, "progs");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "progs/flash2");
    strcpy_(dst, "progs/flash");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "progs");
    strcpy_(dst, "/progs");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
    
    strcpy_(src, "progs/flash");
    strcpy_(dst, "progs");
    move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
 */
    
    
    // Command line interface
    while(1) {
        
        keyboard_read(cmd_line, sizeof(cmd_line));

        n = 0;
        n = get_token(cmd_line, n, token);        
            
        // Commands first
        switch (get_command(token)) {
            case LS: 
                struct Root_Entry *dir_entry = current_dir_entry;
                
                get_token(cmd_line, n, dst);   
                
                if (strlen_(dst) != 0) 
                    dir_entry = follow_path (fat, bpb, current_dir_cluster, dst, TEMP_LOAD_ADDR, NULL, NULL, NULL);
 
                list_files(dir_entry, bpb->root_entry_count);              
            break;
            
            case CD:
                get_token(cmd_line, n, dst);                
     
                uint8_t file_specified;
                file_entry = follow_path(fat, bpb, current_dir_cluster, dst, TEMP_LOAD_ADDR, name, &file_specified, &init_cluster);
                               
                if (file_specified) {
                    printf_("'%s' not found bastard!!!\n",dst);
                    break;
                }
                
                current_dir_cluster = init_cluster;
                memcpy_((uint8_t *)current_dir_entry, (uint8_t *)file_entry, bpb->root_entry_count * 32); 
                
                
                // When returning to parent directory, the parent of target directory
                // must be loaded to access the target directory entry to get its name
                if (!strcmp_(dst, "..")) {
                    file_entry++;   // Points the second entry (..)
                    file_entry = load_dir(fat, bpb, file_entry->current_cluster_low, TEMP_LOAD_ADDR);
                    
                    // Searches for the target entry by its cluster
                    for (uint16_t i = 0; i < bpb->root_entry_count; i++, file_entry++)
                        if (file_entry->current_cluster_low == current_dir_cluster) {
                            strcpy_(name, strtok_(file_entry->name," ")); // Remove trailing spaces
                            break;
                        }
                }
                
                if (current_dir_cluster == 0)
                    strcpy_(current_dir, "ROOT");
                else
                    strcpy_(current_dir, name);
                
                break;
                
                
            case CLEAR:
                clear_screen();
            break;
            
            case RST:
                cpu_reset();
            break;
            
            case MORE:
                get_token(cmd_line, n, name);
                                               
                file_entry = find_file(current_dir_entry, bpb->root_entry_count, name);
                
                if (file_entry == 0) {
                    printf_("File '%s' not found bastard!!!\n", name);
                    break;
                }
                
                if (file_entry->attributes != ARCHIVE) {
                    printf_("'%s' is not a file bastard!!!\n", name);
                    break;
                }
                
                init_cluster = file_entry->current_cluster_low;
                load_file(fat, init_cluster, HIGH_MEMORY, bpb, TEMP_LOAD_ADDR);
                more(HIGH_MEMORY, file_entry->size);
            break;
            
            case LINUX:
                //n = get_token(cmd_line, n, linux_img);
                //n = get_token(cmd_line, n, ramdiskfs);
                strcpy_(linux_img,"BZIMAGE IMG");
                strcpy_(ramdiskfs,"INITRD  IMG");
                load_linux(fat, current_dir_entry, bpb, linux_img, ramdiskfs);
            break;
        
            case LOAD:
                n = get_token(cmd_line, n, name);
                
                if (strlen_(name) == 0) {
                    puts_("Sintax: load <file> <address>\n");
                    break;
                }
                
                n = get_token(cmd_line, n, token);
                addr = atoi_(token);
                
                if (strlen_(token) == 0) {
                    puts_("Sintax: load <file> <address>\n");
                    break;
                }
                
                file_entry = find_file(current_dir_entry, bpb->root_entry_count, name);
                
                if (file_entry == 0) {
                    printf_("File %s not found bastard!!!\n", name); 
                    break;
                }
                
                if (file_entry->attributes != ARCHIVE) {
                    printf_("'%s' is not a file bastard!!!\n", name); 
                    break;
                }
                
                init_cluster = file_entry->current_cluster_low;

                if (load_file(fat, init_cluster, addr, bpb, TEMP_LOAD_ADDR) == 0) {
                    printf_("%s: loaded %d bytes at [%X]\n",name, file_entry->size, TEMP_LOAD_ADDR);                
                    printf_("%s: copied %d bytes to [%X]\n",name, file_entry->size, addr);
                }           
            break;
            
            case RUN:
                n = get_token(cmd_line, n, token);
                
                if (strlen_(token) == 0) {
                    puts_("Sintax: run <address>\n");
                    break;
                }
                
                addr = atoi_(token);                        
                void (*func_ptr)(void) = (void (*)(void))addr;        
                func_ptr();
            break;
            
            case DUMP:
                n = get_token(cmd_line, n, token);
                
                if (strlen_(token) == 0) {
                    puts_("Sintax: dump <address>\n");
                    break;
                }
                
                addr = atoi_(token);        
                dump(addr);
            break;
            
            case DOS:
                load_root_dir((uint8_t *)current_dir_entry, bpb, TEMP_LOAD_ADDR);
                dos(current_dir_entry, bpb);
            break;
            
            case PWD:
                struct Root_Entry *dir = current_dir_entry;             
                uint16_t parent_cluster, current_cluster;
                parent_cluster = current_dir_cluster;

                while (parent_cluster != 0) {
                    current_cluster = dir->current_cluster_low;
                    
                    file_entry = dir;
                    file_entry++;   // points the parent entry (..)
                    parent_cluster = file_entry->current_cluster_low; // get parent cluster
                    dir = file_entry = load_dir(fat, bpb, parent_cluster, TEMP_LOAD_ADDR);
                    
                    // Find directory entry
                    for (uint16_t i = 0; i < bpb->root_entry_count; i++, file_entry++)
                        if (file_entry->current_cluster_low == current_cluster) {
                            printf_("<%s",strtok_(file_entry->name," ")); // Removes trailing spaces
                            break;
                        }
                }                
                puts_("<ROOT\n");
            break;
            
            case HISTORY:
                doskey_history();
            break;
        
            case MEM:
                mem_report();
            break;
            
            case GET_TIME:
                time();
            break;
            
            case SET_TIME:
                stime(&cmd_line[n]); // n: skips command 'stime'              
            break;
            
            case MEM_WRITE:                
                mem_write(&cmd_line[n]);// n: skips the command 'mwrite'
            break;
            
            case COPY:               
                n = get_token(cmd_line, n, src);
                
                if (strlen_(src) == 0) {
                    puts_("Sintax: cp <src_file> <destination file or directory>\n");
                    break;
                }
                
                n = get_token(cmd_line, n, dst);
                
                if (strlen_(dst) == 0) {
                    puts_("Sintax: cp <src_file> <destination file or directory>\n");
                    break;
                }                
               
                //strtok_(cmd_line, " "); // Skip copy command
                //strcpy_(src, strtok_(0, " "));
                //strcpy_(dst, strtok_(0, " "));

                copy_file(fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
            break;
            
            case MKDIR:
                n = get_token(cmd_line, n, token);
                
                if (strlen_(token) == 0) {
                    puts_("Sintax: mkdir <name>\n");
                    break;
                }
                
                make_dir (fat, bpb, current_dir_entry, current_dir_cluster, token, TEMP_LOAD_ADDR);
            break;
            
            case RM:
                n = get_token(cmd_line, n, token);
                
                if (strlen_(token) == 0) {
                    puts_("Sintax: rm <name>\n");
                    break;
                }
                
                remove_file (fat, bpb, current_dir_entry, current_dir_cluster, token, TEMP_LOAD_ADDR);
            break;
            
            case MV:               
                n = get_token(cmd_line, n, src);
                
                if (strlen_(src) == 0) {
                    puts_("Sintax: mv <name> <new name>\n");
                    break;
                }
                
                n = get_token(cmd_line, n, dst);
                
                if (strlen_(dst) == 0) {
                    puts_("Sintax: mv <name> <new name>\n");
                    break;
                }                

                move (fat, bpb, current_dir_entry, current_dir_cluster, src, dst, TEMP_LOAD_ADDR);
            break;
            
            // Then test for executables
            default:
                if (cmd_line[0] == '\0')    // cmd_line is  empty
                    break;
                
                file_entry = find_file(current_dir_entry, bpb->root_entry_count, cmd_line);
                
                if (file_entry == 0) {
                    printf_("%s: command not found bastard!!!\n", cmd_line);
                    break;
                }
                
                if (file_entry->attributes == DIRECTORY) {
                    printf_("%s: is a directory bastard!!!\n", cmd_line);
                    break;
                } 
                
                init_cluster = file_entry->current_cluster_low;

                load_file(fat, init_cluster, HIGH_MEMORY, bpb, TEMP_LOAD_ADDR);                   
                printf_("%s: loaded %d bytes at [%X]\n",cmd_line, file_entry->size, TEMP_LOAD_ADDR);                
                printf_("%s: copied %d bytes to [%X]\n",cmd_line, file_entry->size, HIGH_MEMORY);
                func_ptr = (void (*)(void))HIGH_MEMORY;

                // Fires loaded program
                func_ptr();  
            break;
        };

        prompt(current_dir); 
    }      
}


