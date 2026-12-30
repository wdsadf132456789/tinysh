Name:           tinysh
Version:        0.5
Release:        1
Summary:        Small fish-flavoured, bash-like shell
License:        Custom
URL:            https://github.com/wdsadf132456789/tinysh
Source0:        %{name}-%{version}.tar.gz
BuildRequires:  gcc
BuildRequires:  make
Requires:       glibc

%description
tinysh is a small, dependency-free interactive and scripting shell.
It provides everyday bash features (quoting, variables, pipelines,
redirections, command lists, globbing) with a fish-style line editor.

%prep
%setup -q

%build
./configure --prefix=%{_prefix}
make %{?_smp_mflags}

%check
make check

%install
make DESTDIR=%{buildroot} PREFIX=%{_prefix} install

%post
if [ ! -e /etc/shells ]; then
  : > /etc/shells
fi
if ! grep -qxF /usr/bin/tinysh /etc/shells; then
  printf '%s\n' /usr/bin/tinysh >> /etc/shells
fi

%preun
if [ "$1" = 0 ]; then
  if [ -e /etc/shells ]; then
    sed -i '\|^/usr/bin/tinysh$|d' /etc/shells
  fi
fi

%files
%{_bindir}/tinysh
%{_mandir}/man1/tinysh.1*
%{_datadir}/doc/tinysh/README.md
%{_datadir}/licenses/tinysh/LICENSE
