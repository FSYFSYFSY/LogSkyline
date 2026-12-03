// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LogSkylineCharacter.h"
#include "SwordmanCharacter.generated.h"

class UStaticMeshComponent;
class UAnimMontage;

/**
 * 持剑角色：在 ALogSkylineCharacter（空手基础角色）之上追加武器玩法。
 *
 * 拆分原则：
 *   父类负责「所有角色都有」的部分 —— 移动、跳跃、视角、连招框架、伤害判定、血条、死亡；
 *   本类负责「只有持剑角色才有」的部分 —— 随身的剑、拔剑 / 收剑流程、剑的连招配置。
 *
 * 父类对剑一无所知：它只留出五个虚函数口子（CanBeginAttack / IsActionLocked /
 * SelectComboMontage / SelectAirAttackMontage / GetActiveComboSteps），由本类接管
 * 「什么时候不能出招、用哪套动作、算哪张伤害表」。
 *
 * 注意本类**没有**重写 IsMoveLocked：父类用它在攻击期间拒绝移动输入，
 * 而换武器期间必须允许 WASD（空中靠它控制飘移方向），所以移动只锁攻击这一层。
 */
UCLASS()
class ASwordmanCharacter : public ALogSkylineCharacter
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  组件
	// ========================================================================

	/** 剑的静态网格体。初始挂在骨架的 weapon_back socket 上，拔剑时切到 weapon_r。
	 *  用哪个网格体在角色蓝图的组件详情里指定 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Weapon", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> SwordMesh;

protected:

	// ========================================================================
	//  零、输入
	// ========================================================================

	/** 拔剑 / 收剑键。绑定在本类，因为只有持剑角色才有这个动作；
	 *  键位仍然配在 IMC_Default 里，父类不认识这个动作 */
	UPROPERTY(EditDefaultsOnly, Category="Combat|Input")
	UInputAction* DrawWeaponAction;

	// ========================================================================
	//  一、剑的动画资源
	// ========================================================================

	/** 持剑三段刺击蒙太奇。Section 名与父类的 AttackMontage 相同（Melee01/02/03），
	 *  这样跳段逻辑两套共用，区别只在“播哪一个” */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Animation")
	UAnimMontage* SwordComboMontage;

	/** 拔剑蒙太奇。播完自动把剑从背后切到右手，并进入持剑状态 */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Animation")
	UAnimMontage* DrawWeaponMontage;

	/** 持剑状态下从空中按 A 播放的蒙太奇。单段：跳起来只出一刀，播完自然解锁。
	 *  【注意】这条序列必须取消 Enable Root Motion（在动画序列上，不在蒙太奇上），
	 *  否则角色会在半空原地悬停、落地位置对不上 */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Animation")
	UAnimMontage* SwordAirAttackMontage;

	// ========================================================================
	//  二、剑的连击配置
	// ========================================================================

	/** 持剑连招配置：Section 名 + 每段伤害（1 / 1 / 2）。
	 *  只有“确实在播剑的蒙太奇”时才会用到，避免和空手那套错配 */
	UPROPERTY(EditAnywhere, Category = "Combat|Combo")
	TArray<FComboStepInfo> SwordComboSteps = {
		{ FName(TEXT("Melee01")), 1.0f },
		{ FName(TEXT("Melee02")), 1.0f },
		{ FName(TEXT("Melee03")), 2.0f }
	};

	/** 持剑空中攻击的伤害表。空中只有一段，所以只配一项（第 0 项的 SectionName 不参与跳段）。
	 *  以后要做空中二连：把它扩成多项，并在空中蒙太奇里加同名 Section 即可，代码不用改 */
	UPROPERTY(EditAnywhere, Category = "Combat|Combo")
	TArray<FComboStepInfo> SwordAirAttackSteps = {
		{ FName(TEXT("Default")), 2.0f }
	};

	// ========================================================================
	//  三、武器运行时状态
	// ========================================================================

	/** 当前是否持剑。决定攻击时用哪套蒙太奇、哪套连击配置 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Weapon")
	bool bIsArmed = false;

	/** 是否正在播拔剑蒙太奇。期间锁移动、锁攻击，避免动作被打断。
	 *  纯运行时状态，不需要存进资产 */
	bool bIsDrawing = false;

	/** 是否正在播收剑蒙太奇。和 bIsDrawing 对称：同样锁移动、锁攻击。
	 *  单独一个标志位是必要的 —— 两个动作方向相反，但都需要“正在切换武器”这个语义 */
	bool bIsSheathing = false;

	/** 剑挂在背部时的相对变换。BeginPlay 时从组件的初始姿态缓存一份，
	 *  因为拔剑会把相对变换清零，收剑时要靠它还原成蓝图里调好的背剑姿势 */
	FTransform SwordBackTransform;

	// ========================================================================
	//  四、生命周期
	// ========================================================================

	/** 在父类初始化之后缓存背剑姿态（必须在任何拔剑动作之前） */
	virtual void BeginPlay() override;

	/** 在父类的绑定之外，额外接上拔剑键。
	 *  【必须】第一行调用 Super::SetupPlayerInputComponent，
	 *  否则跳跃 / 移动 / 视角 / 攻击四条绑定全部失效，而且不会报错 */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	// ========================================================================
	//  五、父类扩展点（override）
	// ========================================================================

	/** 换武器期间不许出招：这两个动作不能被攻击打断，而且剑的位置还在变化中 */
	virtual bool CanBeginAttack() const override;

	/** 在父类的锁之外，再加上拔剑 / 收剑两段时间 */
	virtual bool IsActionLocked() const override;

	/** 持剑时用剑的连招，空手时退回父类（拳） */
	virtual UAnimMontage* SelectComboMontage() const override;

	/** 持剑时用剑的空中动作，空手时退回父类（父类返回空，即不做空中攻击） */
	virtual UAnimMontage* SelectAirAttackMontage() const override;

	/** 蒙太奇换到剑那一套，伤害表也要跟着换 */
	virtual const TArray<FComboStepInfo>& GetActiveComboSteps() const override;

	// ========================================================================
	//  六、拔剑 / 收剑（内部流程）
	// ========================================================================

	/** 拔剑蒙太奇结束回调。没被打断才算成功，把剑从背后切到右手 */
	void OnDrawWeaponEnded(UAnimMontage* Montage, bool bInterrupted);

	/** 收剑：把拔剑蒙太奇倒着播一遍，播完把剑挂回背后。
	 *  一般不用直接调，DoDrawWeapon 会在已持剑时自动转到这里 */
	void DoSheathWeapon();

	/** 收剑蒙太奇结束回调。没被打断才算成功，把剑从右手挂回背后 */
	void OnSheathWeaponEnded(UAnimMontage* Montage, bool bInterrupted);

	/** 把剑挂到指定 socket，并把相对变换置零：背部那套偏移是配在相对变换里的，
	 *  不清掉会带着背剑的旋转一起带到手上 */
	void AttachSwordToSocket(FName SocketName);

	/** 把剑挂回背后，并还原 BeginPlay 时缓存的背部偏移 */
	void AttachSwordToBack();

public:

	// ========================================================================
	//  构造函数
	// ========================================================================

	ASwordmanCharacter();

	// ========================================================================
	//  对外接口
	// ========================================================================

	/** 拔剑输入：播拔剑蒙太奇，期间锁移动与攻击，播完自动切到持剑状态。
	 *  已持剑时自动转去收剑，所以同一个键就能来回切换。
	 *  蓝图里把 IA_DrawWeapon 接到这里 */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void DoDrawWeapon();

	/** 【临时调试】PIE 控制台输入 ToggleArmed 切换持剑状态，走的是和按 1 完全相同的流程 */
	UFUNCTION(Exec)
	void ToggleArmed();
};
