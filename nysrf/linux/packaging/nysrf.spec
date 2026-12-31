# nysrf 拼音输入法 —— Linux RPM 打包
#
# 用法（在装有 rpm-build / gcc-c++ / cmake / fcitx5-devel / gtk3-devel 的机器上）：
#     rpmbuild -ta nysrf-1.0.28.tar.gz
#  或
#     tar xzf nysrf-1.0.28.tar.gz && cd nysrf-1.0.28 && rpmbuild -bb linux/packaging/nysrf.spec
#
# 产物：
#     ~/rpmbuild/RPMS/x86_64/nysrf-1.0.28-1.fc*.x86_64.rpm
#     ~/rpmbuild/RPMS/noarch/nysrf-data-1.0.28-1.noarch.rpm

%define debug_package %{nil}

Name:           nysrf
Version:        1.0.28
Release:        1%{?dist}
Summary:        nysrf 拼音输入法（fcitx5 引擎 + GTK 候选窗）
License:        MIT
URL:            https://localhost/nysrf
Source0:        %{name}-%{version}.tar.gz
BuildRequires:  cmake >= 3.16
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig
BuildRequires:  fcitx5-devel
BuildRequires:  gtk3-devel
Requires:       fcitx5
Requires:       hicolor-icon-theme

%description
nysrf 拼音输入法 Linux 版：fcitx5 输入法引擎 + GTK3 候选窗。
与 Windows 版共用同一套词库与切分/打分算法（dict.bin / extra.txt /
charfreq.txt / bigram.bin 二进制格式完全一致）。

%package data
Summary:        nysrf 词库数据（103 套主题 + 拼音词库）
BuildArch:      noarch

%description data
nysrf 拼音输入法的词库与皮肤资源，与 Windows 版共用同一份数据。

%package devel
Summary:        nysrf 开发头文件
Requires:       %{name}%{?_isa} = %{version}-%{release}

%description devel
nysrf 引擎核心的 C++ 头文件，供二次开发。

%prep
%setup -q

%build
%cmake -S linux -B build-linux \
       -DCMAKE_BUILD_TYPE=Release \
       -DCMAKE_INSTALL_PREFIX=%{_prefix} \
       -DCMAKE_INSTALL_LIBDIR=%{_libdir} \
       -DCMAKE_INSTALL_DATADIR=%{_datadir}
%cmake_build

%install
%cmake_install
# 主题与图标
install -d %{buildroot}%{_datadir}/nysrf/themes
cp -a themes/*.theme %{buildroot}%{_datadir}/nysrf/themes/ 2>/dev/null || true
cp -a themes/img   %{buildroot}%{_datadir}/nysrf/themes/ 2>/dev/null || true

%post
# 清 fcitx5 缓存，让新引擎立刻出现在输入法列表里
if [ -x %{_bindir}/fcitx5-remote ]; then
  su -l "$(stat -c %U /run/user/*/ 2>/dev/null | head -1)" \
      -c '%{_bindir}/fcitx5-remote -r' >/dev/null 2>&1 || true
fi

%postun
%{_bindir}/fcitx5-remote -r >/dev/null 2>&1 || true

%files
%license LICENSE 2>/dev/null || true
%{_libdir}/fcitx5/nysrf-fcitx5.so
%{_datadir}/fcitx5/addon/nysrf.conf
%{_datadir}/fcitx5/addon/nysrf-addon.conf
%{_datadir}/fcitx5/inputmethod/nysrf.desktop
%{_bindir}/nysrf-cli

%files data
%{_datadir}/nysrf/
%{_datadir}/nysrf/themes/

%files devel
%{_includedir}/nysrf/

%changelog
* Mon Oct 26 2026 nysrf <dev@localhost> - 1.0.28-1
- 首次 Linux 移植版本：fcitx5 引擎 + GTK3 候选窗 + 词库资源
