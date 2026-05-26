#include "yv/extract.hpp"
#include <iostream>
#include <cassert>
using namespace yv::extract;

void test_detect() {
    assert(detect("file.tar.gz") == ArchiveFormat::TarGz);
    assert(detect("file.zip") == ArchiveFormat::Zip);
    assert(detect("file.tar.bz2") == ArchiveFormat::TarBz2);
    assert(detect("file.tar.xz") == ArchiveFormat::TarXz);
    assert(detect("file.tar") == ArchiveFormat::Tar);
    assert(detect("file.tgz") == ArchiveFormat::TarGz);
    std::cout << "  PASS: archive format detection" << std::endl;
}
int main() {
    std::cout << "=== Extract Test Suite ===" << std::endl;
    test_detect();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
