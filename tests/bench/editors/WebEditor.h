class Panel final : public WebBrowserComponent {
public:
    explicit Panel(Processor& model)
        : WebBrowserComponent(Options{}
              .withNativeIntegrationEnabled()
              .withResourceProvider(resource)
              .withEventListener("ready", [&model, this](var) { showRoot(model.currentRoot()); })
              .withEventListener("advance", [&model](var) { model.advance(); })) {
        goToURL(getResourceProviderRoot());
    }

    void showRoot(int value) { emitEventIfBrowserIsVisible("root", value); }

private:
    bool pageAboutToLoad(const String& url) override { return url == getResourceProviderRoot(); }

    static std::optional<Resource> resource(const String& path) {
        if (path != "/") return std::nullopt;
        static constexpr char page[] = R"HTML(<!doctype html>
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'">
<style>
body { background:#222632; color:white; font:16px system-ui; user-select:none; margin:0 }
button { position:absolute; left:16px; top:58px; width:112px; height:36px }
span { position:absolute; left:144px; top:58px; line-height:36px }
i { position:absolute; top:106px; width:30px; height:94px; background:#fafafa }
i.black { z-index:1; width:18px; height:54px; background:#10121a }
i.lit { background:#40cda2 }
</style>
<button>Root &gt;</button><span></span>
<script>
const keys = [];
let x = 16;
for (let i = 0; i < 24; ++i) {
    const black = [1,3,6,8,10].includes(i % 12);
    const key = document.createElement('i');
    key.classList.toggle('black', black);
    key.style.left = (black ? x - 10 : x) + 'px';
    if (!black) x += 32;
    keys.push(document.body.appendChild(key));
}
const bridge = window.__JUCE__.backend;
bridge.addEventListener('root', root => {
    document.querySelector('span').textContent = 'Root: ' + root;
    keys.forEach((key, i) => key.classList.toggle('lit', [0,4,7].includes(i - root)));
});
document.querySelector('button').onclick = () => bridge.emitEvent('advance', {});
bridge.emitEvent('ready', {});
</script>)HTML";
        const auto* bytes = reinterpret_cast<const std::byte*>(page);
        return Resource{{bytes, bytes + sizeof(page) - 1}, "text/html"};
    }
};
