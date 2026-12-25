#pragma once
#include <Arduino.h>
#include <map>
#include <vector>
struct Preferences {
  inline static std::map<std::string,std::vector<uint8_t>> db;
  inline static bool failWrite=false;
  bool begin(const char*, bool) {return true;}
  void end() {}
  bool isKey(const char* key) {return db.count(key);}
  size_t getBytesLength(const char* key) {return isKey(key) ? db.at(key).size() : 0;}
  size_t getBytes(const char* key, void* ptr, size_t len) {
    size_t n=getBytesLength(key);
    if (!n || n>len) return 0;
    memcpy(ptr,db.at(key).data(),n);
    return n;
  }
  size_t putBytes(const char* key,const void* ptr,size_t len) {
    if (failWrite) return 0;
    auto bytes=static_cast<const uint8_t*>(ptr);
    db[key].assign(bytes,bytes+len);
    return len;
  }
  uint8_t getUChar(const char* k,uint8_t d) {return getBytesLength(k)==1 ? db[k][0]:d;}
  int8_t getChar(const char* k,int8_t d) {return getUChar(k,d);}
  bool getBool(const char* k,bool d) {return getUChar(k,d);}
  String getString(const char* k,const char* d) {
    return isKey(k) ? String(reinterpret_cast<const char*>(db[k].data())) : String(d);
  }
  bool remove(const char* k) {return db.erase(k);}
  bool clear() {db.clear();return true;}
};
