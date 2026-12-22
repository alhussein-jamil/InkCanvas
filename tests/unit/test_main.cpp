#include "test_helpers.hpp"

int main() {
    runDisplayPresenterTests();
    runWorkspaceHomeTests();
    runCanvasTests();
    runStorageTests();
    runWorkspaceEditingTests();
    runInputGestureTests();
    std::puts("All InkCanvas tests passed.");
    return 0;
}
