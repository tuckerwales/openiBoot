/*
 * openiboot.S.h
 *
 * Copyright 2010 iDroid Project
 *
 * This file is part of iDroid. An android distribution for Apple products.
 * For more information, please visit http://www.idroidproject.org/.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
 * of the License, or (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#ifndef OPENIBOOT_S_H
#define OPENIBOOT_S_H

#
#	Structures
#

# InterruptHandler
.equ InterruptHandler.handler, 0x0
.equ InterruptHandler.token, (InterruptHandler.handler + 0x4)
.equ InterruptHandler.useEdgeIC, (InterruptHandler.token + 0x4)

# TaskDescriptor
# These must match struct TaskDescriptor in includes/openiboot.h. The struct is
# not packed, and TaskState is a 1-byte enum (arm-none-eabi uses -fshort-enums),
# so there is padding after "state" and before "sleepEvent" (8-byte aligned
# because Event contains uint64_t). tasks.c checks every offset at compile time.
.equ TaskDescriptor.identifier1,		0x00
.equ TaskDescriptor.taskList,			0x04
.equ TaskDescriptor.runqueueList,		0x0c
.equ TaskDescriptor.state,			0x14
.equ TaskDescriptor.criticalSectionNestCount,	0x18
.equ TaskDescriptor.savedRegisters,		0x1c
.equ TaskDescriptor.sleepEvent,			0x48
.equ TaskDescriptor.linked_list_3,		0x68
.equ TaskDescriptor.exitState,			0x70
.equ TaskDescriptor.taskRoutine,		0x74
.equ TaskDescriptor.unknown_passed_value,	0x78
.equ TaskDescriptor.storage,			0x7c
.equ TaskDescriptor.storageSize,		0x80
.equ TaskDescriptor.taskName,			0x84
.equ TaskDescriptor.identifier2,		0x94
.equ TaskDescriptorIdentifier1, 0x7461736b
.equ TaskDescriptorIdentifier2,	0x74736b32

# TaskRegisterState
.equ TaskRegisterState.r4,		0x00
.equ TaskRegisterState.r5,		0x04
.equ TaskRegisterState.r6,		0x08
.equ TaskRegisterState.r7,		0x0c
.equ TaskRegisterState.r8,		0x10
.equ TaskRegisterState.r9,		0x14
.equ TaskRegisterState.r10,		0x18
.equ TaskRegisterState.r11,		0x1c
.equ TaskRegisterState.sp,		0x20
.equ TaskRegisterState.lr,		0x24

#endif

