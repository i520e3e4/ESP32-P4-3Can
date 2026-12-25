#pragma once
#include <Arduino.h>
#include <cassert>
#include <functional>
#include <map>
#include <vector>

enum HTTPMethod { HTTP_GET, HTTP_POST };
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
struct HTTPUpload {
  HTTPUploadStatus status;
  String name, filename;
  uint8_t buf[8] = {};
  size_t currentSize = 0, totalSize = 0;
};

// Dispatch to the handlers registered by the real AppWebServer. All requests,
// response bodies and upload events stay in this process.
class WebServer {
public:
  using Handler = std::function<void()>;
  using Args = std::vector<std::pair<String, String>>;
  inline static WebServer* active = nullptr;
  String marker;
  struct Response {
    int code = 0;
    std::map<std::string, String> headers;
    String type, body;
  } response;

  explicit WebServer(int) {}
  void collectHeaders(const char** names, size_t n) {
    for (size_t i = 0; i < n; ++i) if (std::strcmp(names[i], "X-P4-Request") == 0) collect = true;
  }
  void on(const char* path, HTTPMethod method, Handler done, Handler chunk = {}) {
    routes[{method, path}] = {done, chunk};
  }
  void onNotFound(Handler h) { missing = h; }
  void begin() { active = this; }
  void handleClient() {}
  String header(const char* key) const {
    return collect && !std::strcmp(key, "X-P4-Request") ? marker : String{};
  }
  int args() const { return static_cast<int>(params.size()); }
  String argName(int i) const { return params.at(i).first; }
  String arg(int i) const { return params.at(i).second; }
  bool hasArg(const char* key) const {
    for (const auto& item : params) if (item.first == key) return true;
    return false;
  }
  String arg(const char* key) const {
    for (const auto& item : params) if (item.first == key) return item.second;
    return "";
  }
  void sendHeader(const char* key, const char* val) { response.headers[key] = val; }
  void send(int code, const char* type, const String& body) {
    assert(!response.code);
    response.code = code;
    response.type = type;
    response.body = body;
  }
  void send_P(int code, const char* type, const char* body, size_t n) {
    send(code, type, String(body, n));
  }
  bool hasUpload() const { return uploading; }
  HTTPUpload& upload() { return file; }

  int request(HTTPMethod method, const char* path, Args data = {}) {
    response = {};
    params = data;
    auto route = routes.find({method, path});
    if (route == routes.end()) missing();
    else route->second.done();
    return response.code;
  }
  void chunk(HTTPUploadStatus status, const char* filename, const char* name = "firmware") {
    uploading = true;
    file.status = status;
    file.filename = filename;
    file.name = name;
    if (status == UPLOAD_FILE_START) file.totalSize = 0;
    if (status != UPLOAD_FILE_WRITE) file.currentSize = 0;
    routes.at({HTTP_POST, "/api/ota"}).chunk();
    if (status == UPLOAD_FILE_WRITE) file.totalSize += file.currentSize;
    uploading = false;
  }
  void stream(const char* filename, const char* bytes, size_t n) {
    while (n) {
      file.currentSize = std::min(n, sizeof(file.buf));
      std::memcpy(file.buf, bytes, file.currentSize);
      bytes += file.currentSize;
      n -= file.currentSize;
      chunk(UPLOAD_FILE_WRITE, filename);
    }
  }
private:
  struct Route { Handler done, chunk; };
  std::map<std::pair<HTTPMethod, std::string>, Route> routes;
  Handler missing;
  Args params;
  bool collect = false, uploading = false;
  HTTPUpload file{};
};
