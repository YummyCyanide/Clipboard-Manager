// Which icon a text clip gets, judged from its title (the first 120 characters on one line)
enum { I_LINK=5, I_CODE=6 };
static int TextIcon(const std::wstring& t,int fallback){
    size_t a=t.find_first_not_of(L' '); if(a==std::wstring::npos) return fallback;
    std::wstring s=t.substr(a,t.find_last_not_of(L' ')-a+1);
    for(wchar_t& c:s) if(c>=L'A'&&c<=L'Z') c+=32;
    auto starts=[&](const wchar_t* p){ return s.compare(0,wcslen(p),p)==0; };
    auto has=[&](const wchar_t* p){ return s.find(p)!=std::wstring::npos; };
    // link: one word that is a web address
    if(s.find(L' ')==std::wstring::npos)
        for(const wchar_t* p:{L"http://",L"https://",L"ftp://",L"www.",L"mailto:"}) if(starts(p)&&s.size()>wcslen(p)) return I_LINK;
    // code: a clear opening, or at least two typical marks
    for(const wchar_t* p:{L"#include",L"#define ",L"#!/",L"<?php",L"<?xml",L"<!doctype",L"<html",L"<div",L"<svg",
        L"@echo off",L"git ",L"npm ",L"pip install",L"sudo ",L"apt ",L"apt-get ",L"$ "})
        if(starts(p)) return I_CODE;
    int n=0;
    for(const wchar_t* p:{L"();",L"){",L") {",L"};",L"; }",L"=>",L"->",L"::",L"==",L"!=",L"&&",L"||",L"</",L"/>",L"{\"",L"\":",L"+="}) if(has(p)) n++;
    for(const wchar_t* p:{L"def ",L"function ",L"const ",L"let ",L"var ",L"static ",L"public ",L"private ",L"class ",L"import ",L"from ",L"return ",L"select ",L"void "})
        if(starts(p)){ n++; break; }
    if(!s.empty()&&(s.back()==L';'||s.back()==L'{'||s.back()==L'}')) n++;
    return n>=2?I_CODE:fallback;
}
