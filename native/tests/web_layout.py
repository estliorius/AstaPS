"""Responsive browser checks that never log control values or page text."""


def check_controls(test, page):
    result = page.evaluate("""() => {
        const issues = [];
        const controls = [];
        const selectors = "button, input, select, textarea, summary";
        if (document.documentElement.scrollWidth > innerWidth + 1) issues.push("horizontal overflow");
        for (const [index, node] of [...document.querySelectorAll(selectors)].entries()) {
            if (!node.checkVisibility() || getComputedStyle(node).visibility === "hidden") continue;
            const rect = node.getBoundingClientRect();
            if (!rect.width || !rect.height) continue;
            const name = node.localName + "[" + index + "]";
            if (rect.left < -1 || rect.right > innerWidth + 1) issues.push(name + " outside viewport");
            const x = rect.left + rect.width / 2, y = rect.top + rect.height / 2;
            // Chromium may round a fractional center past the last visible
            // pixel. Hit-test the containing pixel, including edge controls.
            if (x >= 0 && x < innerWidth && y >= 0 && y < innerHeight &&
                !node.disabled && getComputedStyle(node).pointerEvents !== "none" &&
                !node.contains(document.elementFromPoint(Math.floor(x), Math.floor(y)))) issues.push(name + " obscured");
            for (const [other, bounds] of controls) {
                const overlap = (a, b, c, d) => Math.min(b, d) - Math.max(a, c);
                if (overlap(rect.left, rect.right, bounds.left, bounds.right) > 1 &&
                    overlap(rect.top, rect.bottom, bounds.top, bounds.bottom) > 1) {
                    issues.push(name + " overlaps " + other);
                }
            }
            controls.push([name, rect]);
        }
        return {width: innerWidth, issues};
    }""")
    test.assertFalse(result["issues"], result)
