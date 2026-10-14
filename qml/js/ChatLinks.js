.pragma library

function escapeHtml(text) {
    return text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
        .replace(/>/g, "&gt;").replace(/"/g, "&quot;").replace(/'/g, "&#39;");
}

function format(text) {
    text = String(text);
    var pattern = /\b(?:https?:\/\/|www\.)[^\s<>"']+/gi;
    var output = "", offset = 0, match;
    while ((match = pattern.exec(text)) !== null) {
        var url = match[0].replace(/[.,!?;:]+$/, "");
        // Keep balanced brackets in Wikipedia-style URLs, excluding surrounding punctuation.
        var pairs = [["(", ")"], ["[", "]"], ["{", "}"]];
        var trimmed = true;
        while (trimmed && url.length) {
            trimmed = false;
            for (var i = 0; i < pairs.length; ++i) {
                if (url.charAt(url.length - 1) === pairs[i][1]
                        && url.split(pairs[i][1]).length > url.split(pairs[i][0]).length) {
                    url = url.slice(0, -1).replace(/[.,!?;:]+$/, "");
                    trimmed = true;
                }
            }
        }
        var href = /^www\./i.test(url) ? "https://" + url : url;
        output += escapeHtml(text.slice(offset, match.index));
        output += '<a href="' + escapeHtml(href) + '">' + escapeHtml(url) + '</a>';
        offset = match.index + url.length;
    }
    return (output + escapeHtml(text.slice(offset))).replace(/\r\n|\r|\n/g, "<br/>");
}
