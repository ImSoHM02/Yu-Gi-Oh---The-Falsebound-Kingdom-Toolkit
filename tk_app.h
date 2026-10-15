/*
 * The Falsebound Kingdom Toolkit: the application object (tk_app.cpp). main (tk_main.cpp) starts Aurora and the HSD library,
 * optionally opens the --disc synchronously (the command-line modes need it before the first frame), then calls run().
 */
#ifndef TK_APP_H
#define TK_APP_H

#include <memory>
#include <string>

#include "tk_tab.h"

namespace tk {

class App {
public:
    App();
    ~App();
    /* The frame loop until the window closes or a test run ends. `preloaded` is a disc from load_disc_now (or null). */
    int run(const char* aurora_user_path, std::shared_ptr<void> preloaded);
    Context& context();

    /* Opens a disc on the calling thread (the same work as File > Open ISO, which does it in the background). */
    static std::shared_ptr<void> load_disc_now(const std::string& path, bool verify, std::string& error, std::string& warning);
    static MvDisc* preloaded_mv(const std::shared_ptr<void>& p);
    static MvCatalog* preloaded_cat(const std::shared_ptr<void>& p);

    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};

} // namespace tk

#endif
