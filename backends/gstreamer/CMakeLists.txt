find_package(PkgConfig REQUIRED)

pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET GLOBAL
                  "gstreamer-1.0>=1.24" "gstreamer-app-1.0>=1.24")
