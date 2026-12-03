// Copyright Epic Games, Inc. All Rights Reserved.

#include "SwordmanCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "EnhancedInputComponent.h"
#include "LogSkyline.h"


// ============================================================================
//  一、构造与生命周期
// ============================================================================

ASwordmanCharacter::ASwordmanCharacter()
{
	// 剑：初始挂到骨架的 weapon_back socket 上（就是 spine_03 上那个“剑鞘”挂点）。
	// socket 名写错不会报错，剑会静默落到 Mesh 原点（角色脚下）——看到剑在脚底先回来查名字
	SwordMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SwordMesh"));
	SwordMesh->SetupAttachment(GetMesh(), TEXT("weapon_back"));

	// 剑不参与碰撞：它比胶囊体长得多，开碰撞会卡住角色自己的移动、贴着墙把自己顶出去，
	// 还可能被近战扫掠当成敌人命中。打击判定只靠手骨扫掠，不需要剑身碰撞
	SwordMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SwordMesh->SetGenerateOverlapEvents(false);

	// 其余（胶囊体、相机、移动参数）全部由父类构造函数建好，这里不重复
}

void ASwordmanCharacter::BeginPlay()
{
	Super::BeginPlay();

	// 缓存背剑姿态：这套偏移是你在蓝图里给 SwordMesh 调好的相对变换，
	// 拔剑时会被清零，收剑要靠这份缓存还原。
	// 注意父类的 BeginPlay 在“非本地玩家”时会提前 return，但那是它自己的返回，
	// 不影响这里继续执行——所以这段放在 Super 之后对远程端同样有效
	if (IsValid(SwordMesh))
	{
		SwordBackTransform = SwordMesh->GetRelativeTransform();
	}
}

void ASwordmanCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// 先把父类的四条绑定接上（跳跃 / 移动 / 视角 / 攻击）。
	// 漏掉这一句不会报错，只会表现为“角色只能在原地按键、什么都做不了” —— 因为
	// 父类的 SetupPlayerInputComponent 被整个覆盖掉了
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		// 拔剑 / 收剑：按下触发一次。DoDrawWeapon 内部自己判断该拔还是该收，
		// 所以这里不需要像蹲下那样接两个事件
		EnhancedInputComponent->BindAction(DrawWeaponAction, ETriggerEvent::Started, this, &ASwordmanCharacter::DoDrawWeapon);
	}
}


// ============================================================================
//  二、剑：拔剑 / 收剑
// ============================================================================

void ASwordmanCharacter::DoDrawWeapon()
{
	// 已经持剑 → 转去收剑：同一个键来回切换，蓝图只需要接一个入口
	if (bIsArmed)
	{
		DoSheathWeapon();
		return;
	}

	// 守卫：正在拔剑 / 收剑、或者正在攻击（攻击不该被拔剑打断）都不触发
	if (bIsDrawing || bIsSheathing || bIsAttacking)
	{
		return;
	}

	if (!IsValid(DrawWeaponMontage))
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 未指定 DrawWeaponMontage，去角色蓝图的 Combat → Animation 里指定 AM_DrawWeapon"));
		return;
	}

	UAnimInstance* AnimInstance = IsValid(GetMesh()) ? GetMesh()->GetAnimInstance() : nullptr;
	if (!IsValid(AnimInstance))
	{
		return;
	}

	// 先置状态再播：播失败要回滚，否则角色会一直锁着动不了
	bIsDrawing = true;

	const float Duration = AnimInstance->Montage_Play(DrawWeaponMontage);
	if (Duration <= 0.0f)
	{
		bIsDrawing = false;
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 拔剑蒙太奇播放失败，检查 AM_DrawWeapon 里是否有带 Slot 的动画段"));
		return;
	}

	// 必须在 Montage_Play 之后设委托：Montage_Play 会把上一次的结束委托清空
	FOnMontageEnded EndDelegate;
	EndDelegate.BindUObject(this, &ASwordmanCharacter::OnDrawWeaponEnded);
	AnimInstance->Montage_SetEndDelegate(EndDelegate, DrawWeaponMontage);

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 开始拔剑（%.2f 秒）"), Duration);
}

void ASwordmanCharacter::OnDrawWeaponEnded(UAnimMontage* Montage, bool bInterrupted)
{
	bIsDrawing = false;

	// 被打断（死亡、切关卡等）不算拔剑成功：保持空手，剑继续留在背后。
	// 不判断这一项就会出现“剑还在背上，但状态是持剑”的错位
	if (bInterrupted)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 拔剑被中断，保持空手"));
		return;
	}

	bIsArmed = true;
	AttachSwordToSocket(TEXT("weapon_r"));

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 拔剑完成，持剑状态 = 是"));
}

void ASwordmanCharacter::DoSheathWeapon()
{
	// 守卫：没持剑、正在拔剑 / 收剑、正在攻击，都不触发
	if (!bIsArmed || bIsDrawing || bIsSheathing || bIsAttacking)
	{
		return;
	}

	if (!IsValid(DrawWeaponMontage))
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 未指定 DrawWeaponMontage，收剑无法倒放"));
		return;
	}

	UAnimInstance* AnimInstance = IsValid(GetMesh()) ? GetMesh()->GetAnimInstance() : nullptr;
	if (!IsValid(AnimInstance))
	{
		return;
	}

	// 先置状态再播：播失败要回滚，否则角色会一直锁着动不了
	bIsSheathing = true;

	// 负的播放速率 = 倒放：把拔剑蒙太奇从末帧拉回首帧，视觉上正好是“把剑放回背后”。
	// 注意 Montage_Play 传负速率时返回的是负的时长，所以这里不能用 Duration <= 0 判断失败，
	// 只能播完再看结束回调有没有被打断
	AnimInstance->Montage_Play(DrawWeaponMontage, -1.0f);

	// 倒放必须显式把播放位置拨到末尾，否则它会从第 0 帧往回走，一启动就结束
	AnimInstance->Montage_SetPosition(DrawWeaponMontage, DrawWeaponMontage->GetPlayLength());

	// 委托必须在 Montage_Play 之后设
	FOnMontageEnded EndDelegate;
	EndDelegate.BindUObject(this, &ASwordmanCharacter::OnSheathWeaponEnded);
	AnimInstance->Montage_SetEndDelegate(EndDelegate, DrawWeaponMontage);

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 开始收剑（倒放 %.2f 秒）"), DrawWeaponMontage->GetPlayLength());
}

void ASwordmanCharacter::OnSheathWeaponEnded(UAnimMontage* Montage, bool bInterrupted)
{
	bIsSheathing = false;

	// 被打断（死亡、切关卡等）时保持持剑：剑还在手上，状态不能提前改成空手
	if (bInterrupted)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 收剑被中断，保持持剑"));
		return;
	}

	bIsArmed = false;
	AttachSwordToBack();

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 收剑完成，持剑状态 = 否"));
}

void ASwordmanCharacter::AttachSwordToSocket(FName SocketName)
{
	if (!IsValid(SwordMesh) || !IsValid(GetMesh()))
	{
		return;
	}

	// SnapToTarget 系列会把组件的相对位置和旋转都设成 0（等同于“贴到 socket 原点”），
	// 所以背剑那套偏移不会被带到手上；缩放保持不动，避免剑的大小被改掉
	SwordMesh->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, SocketName);

	// 名错时 AttachToComponent 不会报错，只会把剑静默贴到网格体原点（角色脚下），
	// 表现和“socket 位置算错”一模一样。这里留一条提示，省得下次再从脚底查起
	if (!GetMesh()->DoesSocketExist(SocketName))
	{
		UE_LOG(LogLogSkyline, Warning,
			TEXT("[Weapon] 找不到 socket「%s」，剑会落在网格体原点（角色脚下）。检查骨架或网格体上是否建了这个插槽"),
			*SocketName.ToString());
	}
}

void ASwordmanCharacter::AttachSwordToBack()
{
	if (!IsValid(SwordMesh) || !IsValid(GetMesh()))
	{
		return;
	}

	// 先用 KeepRelativeTransform 挂回骨架，再把 BeginPlay 缓存的背剑姿势写回去。
	// 少了第二步，剑会停在 socket 原点（贴在脊柱上、朝前戳）
	SwordMesh->AttachToComponent(GetMesh(), FAttachmentTransformRules::KeepRelativeTransform, TEXT("weapon_back"));
	SwordMesh->SetRelativeTransform(SwordBackTransform);
}


// ============================================================================
//  三、父类扩展点
// ============================================================================

bool ASwordmanCharacter::CanBeginAttack() const
{
	// 父类先判它那一层（基础角色恒为 true，保留这行是为了以后父类加规则时自动继承）
	if (!Super::CanBeginAttack())
	{
		return false;
	}

	// 换武器期间不接受出招：这个动作不能被出招打断，而且剑的位置还在变化中
	return !(bIsDrawing || bIsSheathing);
}

bool ASwordmanCharacter::IsActionLocked() const
{
	// 父类锁的是攻击；这里再叠加换武器的两段时间，
	// 否则拔剑时按 WASD 会边拔边滑步
	if (Super::IsActionLocked())
	{
		return true;
	}

	return bIsDrawing || bIsSheathing;
}

UAnimMontage* ASwordmanCharacter::SelectComboMontage() const
{
	// 持剑就用刺击那套；没配蒙太奇时明确报错，不要悄悄退回空手（否则配置遗漏很难发现）
	if (bIsArmed)
	{
		if (!IsValid(SwordComboMontage))
		{
			UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 已持剑但 SwordComboMontage 未指定，请在角色蓝图里指定 AM_SwordCombo"));
			return nullptr;
		}

		return SwordComboMontage;
	}

	// 空手：交回父类（拳的那一套）
	return Super::SelectComboMontage();
}

UAnimMontage* ASwordmanCharacter::SelectAirAttackMontage() const
{
	// 持剑时用剑的空中动作；没配就明确报错，否则玩家在空中按 A 会毫无反应
	if (bIsArmed)
	{
		if (!IsValid(SwordAirAttackMontage))
		{
			UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 已持剑但 SwordAirAttackMontage 未指定，请在角色蓝图里指定空中攻击蒙太奇"));
			return nullptr;
		}

		return SwordAirAttackMontage;
	}

	// 空手：交回父类（父类没有空中动作，返回空）
	return Super::SelectAirAttackMontage();
}

const TArray<FComboStepInfo>& ASwordmanCharacter::GetActiveComboSteps() const
{
	// 空中攻击用自己的伤害表。放在最前面是因为和地面两套互斥、且更具体：
	// 命中哪张表只看“当前实际在播哪个蒙太奇”，不看角色此刻站在地上还是空中
	if (IsValid(SwordAirAttackMontage) && ActiveComboMontage == SwordAirAttackMontage)
	{
		return SwordAirAttackSteps;
	}

	// 只有“确实在播持剑蒙太奇”时才用持剑的伤害表，避免蒙太奇和配置错配
	if (IsValid(SwordComboMontage) && ActiveComboMontage == SwordComboMontage)
	{
		return SwordComboSteps;
	}

	return Super::GetActiveComboSteps();
}


// ============================================================================
//  四、调试命令（只在 PIE 控制台里有效）
// ============================================================================

void ASwordmanCharacter::ToggleArmed()
{
	// 【调试】有了正式拔剑输入后，这个命令改走同样的流程，
	// 避免出现“状态是持剑、剑却还在背后”的不一致
	if (bIsArmed)
	{
		// 收剑：和按 1 走完全相同的流程，倒放拔剑蒙太奇再挂回背后
		DoSheathWeapon();
		return;
	}

	// 拔剑方向和按 1 完全一致：有动画、期间锁移动与攻击
	DoDrawWeapon();
}
