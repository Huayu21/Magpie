fn main() {
    // Do not use the software-renderer resource embedding: slint-compiler 1.19.1 panics while
    // embedding glyph outlines for large CJK glyphs in that mode (embed_glyphs.rs).
    let config = slint_build::CompilerConfiguration::new()
        .with_style("fluent".into())
        .embed_resources(slint_build::EmbedResourcesKind::EmbedFiles);
    slint_build::compile_with_config("ui/main.slint", config).expect("failed to compile the Slint UI");
}
