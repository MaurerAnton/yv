add_library(yv_virtualenv STATIC src/virtualenv.cpp)
target_include_directories(yv_virtualenv PUBLIC include)
set_target_properties(yv_virtualenv PROPERTIES CXX_STANDARD 20)
