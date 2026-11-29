#pragma once

#include <cstddef>
#include <string_view>

namespace simorch::web {

// Files of the controller web app, embedded at build time (cmake/EmbedFiles.cmake):
//   web/index.html, web/app.js, web/app.css, Bootstrap 5.3 (css + js bundle), Bootstrap Icons.
struct Asset {
    const char* path;              // "index.html", "assets/bootstrap.min.css", ...
    const unsigned char* data;
    std::size_t size;
    const char* mime;
};

const Asset* findAsset(std::string_view path);  // nullptr if unknown

} // namespace simorch::web
