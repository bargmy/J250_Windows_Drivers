/* SPDX-License-Identifier: MIT. File CLI for testing the actual library. */
#include "j250_ir3_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    FILE *file;long length;char *text;struct j250_ir3_binary binary;
    if(argc!=3 && argc!=4)return 2;
    file=fopen(argv[1],"rb");if(!file)return 2;
    if(fseek(file,0,SEEK_END) || (length=ftell(file))<0 || length>4*1024*1024 || fseek(file,0,SEEK_SET)){fclose(file);return 2;}
    text=malloc((size_t)length);if(!text){fclose(file);return 2;}
    if(fread(text,1,(size_t)length,file)!=(size_t)length){fclose(file);free(text);return 2;}fclose(file);
    if(strstr(argv[1],".d3d9") ? j250_ir3_compile_d3d9(text,(size_t)length,&binary,NULL) :
       j250_ir3_compile_tgsi(text,(size_t)length,&binary)){free(text);return 1;}
    free(text);file=fopen(argv[2],"wb");if(!file){j250_ir3_binary_free(&binary);return 2;}
    if(fwrite(binary.words,1,binary.bytes,file)!=binary.bytes){fclose(file);j250_ir3_binary_free(&binary);return 2;}
    fclose(file);
    if(argc==4){
        uint32_t header[2]={binary.abi_version,binary.chip_id};
        size_t bytes=offsetof(struct j250_ir3_binary,pipeline_ready)+sizeof(uint32_t)-
                     offsetof(struct j250_ir3_binary,bytes);
        file=fopen(argv[3],"wb");if(!file){j250_ir3_binary_free(&binary);return 2;}
        if(fwrite(header,1,sizeof(header),file)!=sizeof(header) ||
           fwrite(&binary.bytes,1,bytes,file)!=bytes){fclose(file);j250_ir3_binary_free(&binary);return 2;}
        fclose(file);
    }
    printf("{\"bytes\":%u,\"stage\":%u,\"groups\":%u,\"inputs\":%u,\"outputs\":%u,\"push_ranges\":%u,\"immediates\":%u}\n",
        binary.bytes,binary.stage,binary.instruction_groups,binary.inputs_count,binary.outputs_count,
        binary.push_range_count,binary.immediate_words);
    j250_ir3_binary_free(&binary);return 0;
}
