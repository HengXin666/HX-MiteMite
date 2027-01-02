// The window's pages as the PageHost made them: the one way Main, the shot script, the benches (main.cpp) and the
// self-test reach a page. A page registers itself when made and leaves when dropped; a page not made yet is null.
//   pages.viewer                           // the page, or null
//   pages.withPage("viewer", v => v.path = p)  // now if made, else once it is (in the order asked)
import QtQuick

QtObject {
    id: reg
    property Item viewer: null
    property Item grid: null
    property Item player: null
    property Item anime: null
    property Item recent: null
    property Item settings: null
    property Item welcome: null
    property Item refine: null
    readonly property list<string> keys: ["viewer", "grid", "player", "anime", "recent", "settings", "welcome", "refine"]
    property var waiting: ({}) // key -> [fn], for pages still on their way

    function page(key) { return keys.includes(key) ? reg[key] : null; }
    function withPage(key, fn) {
        const p = page(key);
        if (p) {
            fn(p);
            return;
        }
        const w = waiting[key] || [];
        w.push(fn);
        waiting[key] = w;
    }
    function register(key, item) {
        reg[key] = item;
        const w = waiting[key];
        if (!w)
            return;
        delete waiting[key];
        w.forEach(fn => fn(item));
    }
    function unregister(key, item) {
        if (reg[key] === item)
            reg[key] = null;
    }
}
