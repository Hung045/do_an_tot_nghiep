#pragma once
#include <cstdint>
#include <cstring>

// Đổi giờ và ngày trong câu RMC thành số giây Unix theo UTC cho các năm 2024–2099.
inline uint32_t parseGpsUtc(const char *clock, const char *date) {
    if (!clock || !date || std::strlen(clock)<6 || std::strlen(date)!=6) return 0;
    for (int i=0;i<6;++i)
        if (clock[i]<'0'||clock[i]>'9'||date[i]<'0'||date[i]>'9') return 0;
    if (clock[6]) {
        if (clock[6]!='.' || !clock[7]) return 0;
        for (int i=7;clock[i];++i) if(clock[i]<'0'||clock[i]>'9') return 0;
    }
    const auto pair=[](const char *p){return (p[0]-'0')*10+p[1]-'0';};
    const int y=2000+pair(date+4), m=pair(date+2), d=pair(date);
    const int h=pair(clock), min=pair(clock+2), sec=pair(clock+4);
    if(y<2024||m<1||m>12||h>23||min>59||sec>59) return 0;
    const auto leap=[](int year){return year%4==0 && (year%100!=0||year%400==0);};
    const int daysInMonth[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(d<1||d>daysInMonth[m-1]+(m==2&&leap(y))) return 0;
    uint32_t days=0;
    for(int year=1970;year<y;++year) days+=365+leap(year);
    for(int month=1;month<m;++month) days+=daysInMonth[month-1]+(month==2&&leap(y));
    return (days+d-1)*86400U+h*3600U+min*60U+sec;
}
