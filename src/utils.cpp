#include "utils.h"


//  * File chứa các hàm tiện ích dùng chung.
String parseJsonString(const String& json, const char* key) {
    String search = String("\"") + key + "\":\"";
    int start = json.indexOf(search);

    if (start < 0) return "";

    start += search.length();

    int end = json.indexOf("\"", start);

    if (end < 0) return "";

    return json.substring(start, end);
}

void writeWavHeader(uint8_t* buf, int dataSize) {
    int total = dataSize + 36;

    buf[0]='R'; buf[1]='I'; buf[2]='F'; buf[3]='F';
    buf[4]=total; buf[5]=total>>8; buf[6]=total>>16; buf[7]=total>>24;

    buf[8]='W'; buf[9]='A'; buf[10]='V'; buf[11]='E';

    buf[12]='f'; buf[13]='m'; buf[14]='t'; buf[15]=' ';
    buf[16]=16; buf[17]=0; buf[18]=0; buf[19]=0;

    buf[20]=1;  buf[21]=0;
    buf[22]=1;  buf[23]=0;

    buf[24]=0x80; buf[25]=0x3E; buf[26]=0; buf[27]=0;
    buf[28]=0x00; buf[29]=0x7D; buf[30]=0; buf[31]=0;

    buf[32]=2; buf[33]=0;
    buf[34]=16; buf[35]=0;

    buf[36]='d'; buf[37]='a'; buf[38]='t'; buf[39]='a';
    buf[40]=dataSize; buf[41]=dataSize>>8; buf[42]=dataSize>>16; buf[43]=dataSize>>24;
}

