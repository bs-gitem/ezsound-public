/*
FxSound
Copyright (C) 2025  FxSound LLC

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#include <stdio.h>
#include "wtypes.h"

#include "codedefs.h"
#include "slout.h"
#include "pt_defs.h"
#include "reg.h"

#include "ezRegistryOperations.h"

/*
 * FUNCTION: regRecursiveDeleteFolder_Wide()
 * DESCRIPTION:
 *
 *  Recursively deletes the specified registry folder.
 *
 *  NOTE: If the passed folder does not exist, this function does nothing but still returns OKAY.
 */
int PT_DECLSPEC regRecursiveDeleteFolder_Wide(int i_key_class, wchar_t *wcp_reg_folder_top)
{
	return ez::registry::removeTree(i_key_class, wcp_reg_folder_top,
		[](const wchar_t* path) { return RegDeleteTreeW(HKEY_CURRENT_USER, path); });
}
