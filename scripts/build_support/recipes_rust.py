"""Windows 使用一份 Rust 运行库链接动画、钱包、语音和文档解析。"""

from build_support.recipe import Stage


TLOTTIE_REVISION = "92df98dc209bc39b1e567ec74a8c86a0af5239de"
WALLET_ENGINE_REVISION = "e59e0d89d7ee90c388bf36e3334c5b276f396697"
TINYASR_REVISION = "e034289132667fa8e87dd8d474a4dc59d447b2dc"
TINYLID_REVISION = "dc720ee2289ff0cbf5959a888294be1b928ac072"
TMATH_REVISION = "07d318749f99f6fb876d94191fb816595eb32eb3"
TMARKDOWN_REVISION = "dd7cf4866be733acc1e22becc257143f4720c198"

# 源码版本与钱包补丁共同决定静态库的缓存键。
RUST_STAGES = [
    Stage(
        name="tlottie",
        location="Libraries",
        version="4",
        commands=f"""git init tlottie
cd tlottie
git remote add origin https://github.com/dkaraush/tlottie.git
git fetch --depth=1 origin {TLOTTIE_REVISION}
git checkout FETCH_HEAD
""",
    ),
    Stage(
        name="wallet-engine",
        location="Libraries",
        version="4",
        dependencies=["patches/wallet-engine.patch"],
        commands=f"""SET "GIT_LFS_SKIP_SMUDGE=1"
git init wallet-engine
cd wallet-engine
git remote add origin https://github.com/i582/wallet-engine.git
git fetch --depth=1 origin {WALLET_ENGINE_REVISION}
git checkout FETCH_HEAD
git apply ../patches/wallet-engine.patch
""",
    ),
    Stage(
        name="tinyasr",
        location="Libraries",
        commands=f"""git init tinyasr
cd tinyasr
git remote add origin https://github.com/dkaraush/tinyasr.git
git sparse-checkout set --cone include src
git fetch --depth=1 --filter=blob:none origin {TINYASR_REVISION}
git checkout FETCH_HEAD
""",
    ),
    *[
        Stage(
            name=name,
            location="Libraries",
            commands=f"""git init {name}
cd {name}
git remote add origin https://github.com/{owner}/{name}.git
git fetch --depth=1 origin {revision}
git checkout FETCH_HEAD
""",
        )
        for name, owner, revision in (
            ("tinylid", "dkaraush", TINYLID_REVISION),
            ("tmath", "desktop-app", TMATH_REVISION),
            ("tmarkdown", "desktop-app", TMARKDOWN_REVISION),
        )
    ],
    Stage(
        name="tdesktop_rust",
        location="Libraries",
        version=(
            f"3.{TLOTTIE_REVISION}.{WALLET_ENGINE_REVISION}.{TINYASR_REVISION}."
            f"{TINYLID_REVISION}.{TMATH_REVISION}.{TMARKDOWN_REVISION}"
        ),
        dependencies=["patches/wallet-engine.patch"],
        commands=r"""SET "RUSTUP_HOME=%THIRDPARTY_DIR%\rust\rustup"
SET "CARGO_HOME=%THIRDPARTY_DIR%\rust\cargo"
SET RUSTUP_TOOLCHAIN=1.96.1
SET "PATH=%CARGO_HOME%\bin;%PATH%"
SET "RUST_TARGET=x86_64-win7-windows-msvc"
SET "RUST_BUILD_STD=-Z build-std=std,panic_abort"
SET "RUSTC_BOOTSTRAP=1"
if "%SPECIAL_TARGET%"=="winarm" SET "RUST_TARGET=aarch64-pc-windows-msvc"
if "%SPECIAL_TARGET%"=="winarm" SET "RUST_BUILD_STD="
cargo new --lib --vcs none tdesktop_rust
cd tdesktop_rust
echo pub use ::tlottie;> src\lib.rs
echo pub use ::wallet_engine;>> src\lib.rs
echo pub use ::tinyasr;>> src\lib.rs
echo pub use ::tinylid;>> src\lib.rs
echo pub use ::tmath_c;>> src\lib.rs
echo pub use ::tmarkdown_c;>> src\lib.rs
cargo add --path ..\tlottie --features c-api
cargo add --path ..\wallet-engine
cargo add --path ..\tinyasr --features c-api
cargo add --path ..\tinylid --features c-api
cargo add --path ..\tmath\ffi
cargo add --path ..\tmarkdown\ffi
cargo rustc --lib --release ^
--crate-type staticlib --crate-type cdylib ^
%RUST_BUILD_STD% ^
--target %RUST_TARGET% ^
--config "profile.release.opt-level='z'" ^
--config "profile.release.lto='thin'" ^
--config "profile.release.codegen-units=1" ^
--config "profile.release.panic='unwind'" ^
--config "profile.release.package.tlottie.opt-level=3" ^
--config "profile.release.package.tinyasr.opt-level=3" ^
--config "profile.release.package.tinylid.opt-level=3" ^
--config "profile.release.package.tmath.opt-level=3" ^
--config "profile.release.package.tmarkdown.opt-level=3" ^
--config "target.%RUST_TARGET%.rustflags=['-C','target-feature=+crt-static']" ^
-- --print native-static-libs
mkdir out\lib out\include out\include\tlottie out\include\wallet_engine out\include\tinyasr out\include\tinylid out\include\tmath out\include\tmarkdown out\src out\src\wallet_engine
copy target\%RUST_TARGET%\release\tdesktop_rust.lib out\lib\tdesktop_rust.lib
copy ..\tlottie\include\tlottie.h out\include\tlottie\tlottie.h
copy ..\tinyasr\include\tinyasr.h out\include\tinyasr\tinyasr.h
copy ..\tinylid\include\tinylid.h out\include\tinylid\tinylid.h
copy ..\tmath\include\tmath.h out\include\tmath\tmath.h
xcopy /E /I /Y /Q ..\tmath\replay out\include\tmath
copy ..\tmarkdown\include\tmarkdown.h out\include\tmarkdown\tmarkdown.h
cargo run --manifest-path ..\wallet-engine\bindgen\cpp\bindgen\Cargo.toml --locked -- ^
--library --out-dir out\include\wallet_engine ^
target\%RUST_TARGET%\release\tdesktop_rust.dll
move out\include\wallet_engine\wallet_engine.cpp out\src\wallet_engine\wallet_engine.cpp
""",
    ),
]
