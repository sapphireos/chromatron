
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "debug_printf.h"
#include "bytecode.h"
#include "parser.h"
#include "source.h"

#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>


void show_help(void){

    printf("Usage:\n");
    printf("fx4 <filename>\n");
    printf("Options:\n");
    printf("-h / --help: Show this help message\n");
    printf("-d / --debug: Print debug listing\n");
    printf("-r / --run: Run script\n");
    printf("--extract-source <file.f4b> -o <output.fx4>: Extract embedded source\n");

}

bool is_file_exists(const char *path){

    struct stat sb;

    if(stat(path, &sb) < 0){
        
        return false;
    }

    return true;
}

bool is_dir(const char *path){

    struct stat sb;

    if(stat(path, &sb) < 0){

        perror("lstat");
        exit(EXIT_FAILURE);
    }

    return S_ISDIR(sb.st_mode);
}

bool is_fx4(const char *fname){

    fname = strrchr(fname, '.');

    if(fname != NULL){

        if(strcmp(fname, ".fx4") == 0){

            return true;
        }
    }
    
    return false;
}


void get_output_filename(const char *fname, char *output_buf, int buf_len){

    const char *dot;
    size_t base_len;
    size_t output_len;

    if(buf_len <= 0){

        printf("filename too long\n");
        exit(EXIT_FAILURE);
    }

    dot = strrchr(fname, '.');
    base_len = dot ? (size_t)(dot - fname) : strlen(fname);
    output_len = base_len + 5; // ".f4b" and the null terminator

    if(output_len > (size_t)buf_len){

        printf("filename too long\n");
        exit(EXIT_FAILURE);
    }

    memcpy(output_buf, fname, base_len);
    memcpy(output_buf + base_len, ".f4b", 5);
}

int compile_file(const char *fname, const char *source_path){

    FILE* fp = fopen(fname, "rb");
    long fsize;
    char* buffer;
    vm_t vm = {0};
    int status;
    char output_file[128] = {0};

    if(source_path == NULL){

        source_path = fname;
    }

    if(fp == NULL){

        printf("File read error\n");

        return -1;
    }

    if(fseek(fp, 0, SEEK_END) != 0 ||
       (fsize = ftell(fp)) < 0 ||
       fseek(fp, 0, SEEK_SET) != 0 ||
       (uint64_t)fsize > (uint64_t)((size_t)-1 - 1)){

        fclose(fp);
        printf("File size error\n");

        return -1;
    }

    buffer = malloc((size_t)fsize + 1);

    if(buffer == NULL){

        fclose(fp);
        printf("Out of memory\n");

        return -1;
    }

    if(fread(buffer, 1, (size_t)fsize, fp) != (size_t)fsize){

        free(buffer);
        fclose(fp);
        printf("File read error\n");

        return -1;
    }

    if(fclose(fp) != 0){

        free(buffer);
        printf("File close error\n");

        return -1;
    }

    buffer[fsize] = 0; // null terminate for the parser

    status = parse_str(buffer, source_path, &vm);

    if(status < 0){

        free(buffer);
        printf("Error: %d\n", status);

        vm_deinit(&vm);

        return status;
    }

    vm.source_name = strrchr(source_path, '/');
    vm.source_name = vm.source_name ? vm.source_name + 1 : source_path;
    vm.source_path = source_path;
    vm.source = (const uint8_t *)buffer;
    vm.source_len = (size_t)fsize;

    // set up output file anme
    get_output_filename(fname, output_file, sizeof(output_file));

    // serialize VM to file
    status = vm_serialize(&vm, output_file);

    free(buffer);
    buffer = NULL;
    vm_deinit(&vm);

    if(status < 0){

        printf("Serialization error: %d\n", status);

        return status;
    }

    printf("VM serialized to: %s\n", output_file);

    return 0;
}

int extract_source_file(const char *fname, const char *output_fname){

    uint8_t *source = NULL;
    size_t source_len = 0;
    char *name = NULL;
    char *path = NULL;
    FILE* fp = NULL;
    int status = -1;

    if(fx4_source_extract(
            fname, &source, &source_len, &name, &path) < 0){

        printf("No valid embedded source found in: %s\n", fname);

        return -1;
    }

    fp = fopen(output_fname, "wb");

    if(fp == NULL){

        printf("Output file error\n");
        goto done;
    }

    if(fwrite(source, 1, source_len, fp) != source_len){

        printf("Output write error\n");
        goto done;
    }

    if(fclose(fp) != 0){

        fp = NULL;
        printf("Output close error\n");
        goto done;
    }

    fp = NULL;
    printf("Embedded source: %s\n", name);
    printf("Original path: %s\n", path);
    printf("Extracted source to: %s\n", output_fname);
    status = 0;

done:
    if(fp != NULL){

        fclose(fp);
    }

    free(source);
    free(name);
    free(path);

    return status;
}

int main(int argc, char **argv){

    // printf("\n");
    printf("FX4 Compiler\n");


    // parse options
    
    bool opt_help = false;
    bool opt_debug = false;
    // bool opt_verbose = false;
    bool opt_run = false;
    bool opt_extract = false;
    const char *fname = NULL;
    const char *output_fname = NULL;

    if(argc == 1){

        opt_help = true;
    }

    for(int i = 1; i < argc; i++){

        if((strcmp(argv[i], "-h") == 0) || (strcmp(argv[i], "--help") == 0)){

            opt_help = true;
        }
        else if((strcmp(argv[i], "-d") == 0) || (strcmp(argv[i], "--debug") == 0)){

            opt_debug = true;
        }
        // else if((strcmp(argv[i], "-v") == 0) || (strcmp(argv[i], "--verbose") == 0)){

        //     opt_verbose = true;
        // }
        else if((strcmp(argv[i], "-r") == 0) || (strcmp(argv[i], "--run") == 0)){

            opt_run = true;
        }
        else if(strcmp(argv[i], "--extract-source") == 0){

            opt_extract = true;
        }
        else if(strcmp(argv[i], "-o") == 0 && i + 1 < argc){

            output_fname = argv[++i];
        }
        else if((argv[i][0] != '-') && (argv[i][1] != '-')){

            fname = argv[i];
        }
    }

    if(opt_help){

        show_help();

        return 0;
    }

    if(fname == NULL){

        printf("No filename given.\n");

        show_help();

        return 0;
    }

    if(opt_extract){

        if(output_fname == NULL){

            printf("--extract-source requires -o <output.fx4>\n");

            return EXIT_FAILURE;
        }

        return extract_source_file(fname, output_fname) == 0 ?
            EXIT_SUCCESS : EXIT_FAILURE;
    }

    printf("Compiling: %s\n", fname);

    if(opt_debug){

        printf("Debug prints enabled\n");
        enable_debug_print();
    }

    if(!is_file_exists(fname)){

        printf("Path does not exist\n");
        exit(EXIT_FAILURE);
    }


    int status = 0;

    if(is_dir(fname)){

        const struct dirent *de;  // Pointer for directory entry

        // opendir() returns a pointer of DIR type. 
        DIR *dr = opendir(fname);

        // opendir returns NULL if couldn't open directory
        if(dr == NULL){
            printf("Could not open current directory\n");
            exit(EXIT_FAILURE);
        }

        char cwd[1024];
        getcwd(cwd, sizeof(cwd)); // remember CWD      

        chdir(fname); // change into target folder

        int count = 0;

        // Refer https://pubs.opengroup.org/onlinepubs/7990989775/xsh/readdir.html
        // for readdir()
        while((de = readdir(dr)) != NULL){

            // skip hidden files
            if(de->d_name[0] == '.'){

                continue;
            }

            if(!is_fx4(de->d_name)){

                continue;
            }

            printf("%s\n", de->d_name);

            {
                char source_path[1024];
                int path_len = snprintf(
                    source_path, sizeof(source_path), "%s/%s", fname, de->d_name);

                if(path_len < 0 || (size_t)path_len >= sizeof(source_path)){

                    printf("Source path too long\n");
                    exit(EXIT_FAILURE);
                }

                status = compile_file(de->d_name, source_path);
            }

            count++;

            if(status < 0){

                printf("Error: %d\n", status);
                exit(EXIT_FAILURE);
            }

            if(opt_run){

                // get output file anme
                char output_file[128] = {0};
                get_output_filename(de->d_name, output_file, sizeof(output_file));

                vm_t new_vm = {0};
                vm_deserialize(&new_vm, output_file);

                status = vm_run_instructions(&new_vm, -1, 0);

                if(status == VM4_STATUS_OK){

                    printf("VM run OK\n");
                }
                else if(status == VM4_STATUS_HALT){

                    printf("VM run OK HALT\n");
                }
                else if(status < 0){

                    printf("!!!!!!!!!!!!!!!!!!\n");
                    printf("VM run failed: %d\n", status);

                    vm_deinit(&new_vm);

                    return status;
                }

                print_vm_state(&new_vm);

                vm_deinit(&new_vm);
            }
        }
        
        printf("Compiled %d files\n", count);

        chdir(cwd); // change back to original CWD

        closedir(dr);
    }
    else{

        if(!is_fx4(fname)){

            printf("File extension is not .fx4!\n");
            exit(EXIT_FAILURE);
        }

        status = compile_file(fname, fname);

        if(status < 0){

            printf("Error: %d\n", status);
            exit(EXIT_FAILURE);
        }

        if(opt_run){

            printf("Starting VM...\n");

            // get output file anme
            char output_file[128] = {0};
            get_output_filename(fname, output_file, sizeof(output_file));

            vm_t new_vm = {0};
            vm_deserialize(&new_vm, output_file);

            status = vm_run_instructions(&new_vm, -1, 0);

            if(status < 0){

                printf("!!!!!!!!!!!!!!!!!!\n");
                printf("VM run failed: %d\n", status);

                vm_deinit(&new_vm);

                return status;
            }

            print_vm_state(&new_vm);

            vm_deinit(&new_vm);

            printf("VM finished\n");
        }
    }

    // success: compile and VM errors exit/return above, so reaching here
    // means every test passed. (Returning the final VM status here made
    // the runner exit non-zero even when all tests were OK.)
    return 0;
}
