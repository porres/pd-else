/*
 * Minimal gettext shim for statically linked Csound 7.
 *
 * Csound's Homebrew-built getstring.c references only three libintl_*
 * symbols. Providing them here removes the runtime dependency on
 * Homebrew's gettext (libintl) without shipping any extra dylib.
 * Localized Csound messages are not used; dgettext is the identity
 * function and the locale helpers forward to the system libc.
 */

#include <locale.h>

char *libintl_dgettext(const char *domainname, const char *msgid)
{
    (void) domainname;
    return (char *) msgid;
}

locale_t libintl_newlocale(int category_mask, const char *locale, locale_t base)
{
    return newlocale(category_mask, locale, base);
}

char *libintl_setlocale(int category, const char *locale)
{
    return setlocale(category, locale);
}
