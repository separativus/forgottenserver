#ifndef FS_TESTS_PRIVATE_ACCESS_H
#define FS_TESTS_PRIVATE_ACCESS_H

/// Hands a test the pointer to a private member, without a friend declaration or a getter in the engine:
/// access rules do not apply to the arguments of an explicit instantiation ([temp.spec]).
///
///     struct LostPercent
///     {
///         using type = double (Player::*)() const;
///         friend type access(LostPercent);
///     };
///     template struct PrivateAccess<LostPercent, &Player::getLostPercent>;
///
///     (player.*access(LostPercent{}))();
template <typename Tag, typename Tag::type Member>
struct PrivateAccess
{
	friend typename Tag::type access(Tag) { return Member; }
};

#endif // FS_TESTS_PRIVATE_ACCESS_H
