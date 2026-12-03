#include <iostream>

#include "winnow/version.hpp"

int main() {
  std::cout << "winnow-edge " << winnow::version() << '\n';
  return 0;
}
